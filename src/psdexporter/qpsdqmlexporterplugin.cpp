// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdimagestore.h>
#include <QtPsdExporter/qpsdqmlexporterplugin.h>
#include <QtPsdExporter/qpsdunsupportednames.h>

#include <QtCore/QCborArray>
#include <QtCore/QCborMap>
#include <QtCore/QDir>
#include <QtCore/QQueue>
#include <QtCore/QScopeGuard>
#include <QtCore/QtMath>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

#include <QtGui/QBrush>
#include <QtGui/QFontMetrics>
#include <QtGui/QGuiApplication>
#include <QtGui/QImageReader>
#include <QtGui/QPainter>
#include <QtGui/QPen>
#include <QtGui/QRawFont>
#include <QtGui/QScreen>
#include <QtCore/QtEndian>

#include <QtPsdCore/qpsdblend.h>
#include <QtPsdCore/QPsdBevlEffect>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEngineDataParser>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdOglwEffect>
#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdCore/QPsdShadowEffect>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/QPsdTypeToolObjectSetting>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/qpsdadjustments.h>
#include <QtPsdGui/qpsdcolorlookup.h>
#include <QtPsdGui/qpsdfontfeatures.h>
#include <QtPsdGui/qpsdlistmarker.h>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdGui/qpsdborder.h>
#include <QtPsdGui/qpsdgradientsampler.h>
#include <QtPsdGui/private/qpsddescriptorcolor_p.h>

QT_BEGIN_NAMESPACE

QPsdQmlExporterPlugin::QPsdQmlExporterPlugin(QObject *parent)
    : QPsdExporterPlugin(parent)
{
}

QPsdQmlExporterPlugin::~QPsdQmlExporterPlugin() = default;

void QPsdQmlExporterPlugin::onBeforeExport(const ExportConfig &) const {}
void QPsdQmlExporterPlugin::onAfterExport(const ExportConfig &) const {}
void QPsdQmlExporterPlugin::adjustComponentRoot(Element &, const QModelIndex &) const {}

QString QPsdQmlExporterPlugin::colorOrBinding(const QPsdAbstractLayerItem *item,
                                              const QString &propertyKey,
                                              const QColor &fallback,
                                              ImportData *imports) const
{
    if (item) {
        const auto bindings = item->variableBindings();
        const auto it = bindings.constFind(propertyKey);
        if (it != bindings.constEnd() && !it.value().isEmpty()) {
            if (imports)
                imports->insert(u"\".\""_s);
            return u"Theme.%1"_s.arg(it.value());
        }
    }
    return u"\"%1\""_s.arg(fallback.name(QColor::HexArgb));
}

QString QPsdQmlExporterPlugin::gradientStopColor(const QPsdAbstractLayerItem *item,
                                                 const QString &prefix,
                                                 int stopIndex,
                                                 const QColor &fallback,
                                                 ImportData *imports) const
{
    return colorOrBinding(item, u"%1.stop%2"_s.arg(prefix).arg(stopIndex), fallback, imports);
}

QString QPsdQmlExporterPlugin::blendModeString(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::Normal:      return u"normal"_s;
    case QPsdBlend::Dissolve:    return u"dissolve"_s;
    case QPsdBlend::Darken:      return u"darken"_s;
    case QPsdBlend::Multiply:    return u"multiply"_s;
    case QPsdBlend::ColorBurn:   return u"colorBurn"_s;
    case QPsdBlend::LinearBurn:  return u"linearBurn"_s;
    case QPsdBlend::DarkerColor: return u"darkerColor"_s;
    case QPsdBlend::Lighten:     return u"lighten"_s;
    case QPsdBlend::Screen:      return u"screen"_s;
    case QPsdBlend::ColorDodge:  return u"colorDodge"_s;
    case QPsdBlend::LinearDodge: return u"linearDodge"_s;
    case QPsdBlend::LighterColor: return u"lighterColor"_s;
    case QPsdBlend::Overlay:     return u"overlay"_s;
    case QPsdBlend::SoftLight:   return u"softLight"_s;
    case QPsdBlend::HardLight:   return u"hardLight"_s;
    case QPsdBlend::VividLight:  return u"vividLight"_s;
    case QPsdBlend::LinearLight: return u"linearLight"_s;
    case QPsdBlend::PinLight:    return u"pinLight"_s;
    case QPsdBlend::HardMix:     return u"hardMix"_s;
    case QPsdBlend::Difference:  return u"difference"_s;
    case QPsdBlend::Exclusion:   return u"exclusion"_s;
    case QPsdBlend::Subtract:    return u"subtract"_s;
    case QPsdBlend::Divide:      return u"divide"_s;
    case QPsdBlend::Hue:         return u"hue"_s;
    case QPsdBlend::Saturation:  return u"saturation"_s;
    case QPsdBlend::Color:       return u"color"_s;
    case QPsdBlend::Luminosity:  return u"luminosity"_s;
    case QPsdBlend::PassThrough:
    case QPsdBlend::Invalid:
    default:                     return QString();
    }
}

QString QPsdQmlExporterPlugin::blendModeName(QPsdBlend::Mode mode)
{
    QString name = blendModeString(mode);
    if (name.isEmpty())
        return QString::fromLatin1(QPsdBlend::toKey(mode)).trimmed();
    name[0] = name[0].toUpper();
    return name;
}

QString QPsdQmlExporterPlugin::adjustmentKindName(const QByteArray &key)
{
    static const std::pair<const char *, const char *> names[] = {
        { "brit", "Brightness/Contrast" }, { "CgEd", "Brightness/Contrast" },
        { "levl", "Levels" }, { "curv", "Curves" }, { "expA", "Exposure" },
        { "vibA", "Vibrance" }, { "hue ", "Hue/Saturation" }, { "hue2", "Hue/Saturation" },
        { "blnc", "Color Balance" }, { "blwh", "Black & White" }, { "phfl", "Photo Filter" },
        { "mixr", "Channel Mixer" }, { "clrL", "Color Lookup" }, { "nvrt", "Invert" },
        { "post", "Posterize" }, { "thrs", "Threshold" }, { "grdm", "Gradient Map" },
        { "selc", "Selective Color" }, { "grnA", "Grain" }, { "clrd", "Camera Raw" },
    };
    for (const auto &[k, name] : names) {
        if (key == k)
            return QString::fromLatin1(name);
    }
    return QString::fromLatin1(key).trimmed();
}

// Whether the adjustment layer provably leaves the layers below as they are,
// so leaving it out loses nothing: a Selective Color with every stored value
// zero, or a Color Lookup with no table, in Normal blend mode (another mode
// would blend the unchanged colours onto themselves)
static bool isIdentityAdjustment(const QPsdAdjustmentLayerItem *adj)
{
    if (!adj || adj->record().blendMode() != QPsdBlend::Normal)
        return false;
    const QByteArray key = adj->adjustmentKey();
    const QVariant value = adj->record().additionalLayerInformation().value(key);
    if (key == "clrL") {
        return QtPsdGui::ColorLookup::fromLayerInformation(value).status()
            == QtPsdGui::ColorLookup::Status::NoTable;
    }
    if (key != "selc")
        return false;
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

namespace { int innerGlowBlendIndex(QPsdBlend::Mode mode); }

// The layer.effect of a colour overlay (a MultiEffect colorization of
// an older export, GE.ColorOverlay or the coloroverlay.frag shader)
static bool isColorOverlayEffect(const QPsdQmlExporterPlugin::Element &layer)
{
    return layer.properties.contains("colorization"_L1) || layer.type == "GE.ColorOverlay"_L1
        || (layer.type == "ShaderEffect"_L1
            && layer.properties.value("fragmentShader"_L1).toString() == "\"coloroverlay.frag.qsb\""_L1);
}

// The layer.effect applyInnerGlow() adds (the final innerglow.frag pass)
static bool isInnerGlowEffect(const QPsdQmlExporterPlugin::Element &layer)
{
    return layer.type == "ShaderEffect"_L1
        && layer.properties.value("fragmentShader"_L1).toString() == "\"innerglow.frag.qsb\""_L1;
}

// A layer.effect applyInnerShadows() adds (the last innershadow.frag pass)
static bool isInnerShadowEffect(const QPsdQmlExporterPlugin::Element &layer)
{
    return layer.type == "ShaderEffect"_L1
        && layer.properties.value("fragmentShader"_L1).toString() == "\"innershadow.frag.qsb\""_L1;
}

// The layer.effect applyBevel() adds (the final bevel.frag pass)
static bool isBevelEffect(const QPsdQmlExporterPlugin::Element &layer)
{
    return layer.type == "ShaderEffect"_L1
        && layer.properties.value("fragmentShader"_L1).toString() == "\"bevel.frag.qsb\""_L1;
}

// The element appendWithOuterGlow() draws a glow with
static const QString outerGlowPrefix = u"_outerglow_"_s;

static const QString innerGlowLayerEnabled = u"GraphicsInfo.api !== GraphicsInfo.Software"_s;

// Whether layer.enabled is the binding that switches the element's
// layer.effect off on the software scene graph, which would show nothing
// of the element otherwise
static bool hasSoftwareGuard(const QPsdQmlExporterPlugin::Element &element)
{
    return element.properties.value("layer.enabled"_L1).toString() == innerGlowLayerEnabled;
}

// Renders the element through a layer; a software guard it has stays
static void enableLayer(QPsdQmlExporterPlugin::Element *element)
{
    if (!hasSoftwareGuard(*element))
        element->properties.insert("layer.enabled"_L1, true);
}

// Whether the element has a layer only to composite its parts (a fill and a
// stroke over it) before its opacity is applied, without a layer.effect
static bool isCompositedOnly(const QPsdQmlExporterPlugin::Element &element)
{
    return element.layers.isEmpty() && !hasSoftwareGuard(element)
        && element.properties.contains("layer.enabled"_L1);
}

// A blended leaf composited for its opacity, in an Item over the whole parent
// that has the layer and the opacity instead: the element's own layer is as
// large as its box and cuts off what is drawn outside (a feathered or partly
// dense vector mask). An element with an id keeps both, as what refers to it
// (a clipped layer's mask, an exported alias) reads its opacity.
static QPsdQmlExporterPlugin::Element compositedInParent(QPsdQmlExporterPlugin::Element element)
{
    if (!element.id.isEmpty() || !isCompositedOnly(element) || !element.properties.contains("opacity"_L1))
        return element;
    QPsdQmlExporterPlugin::Element composited;
    composited.type = "Item"_L1;
    composited.properties.insert("anchors.fill"_L1, "parent"_L1);
    for (const QString &key : { u"layer.enabled"_s, u"opacity"_s })
        composited.properties.insert(key, element.properties.take(key));
    composited.children.append(element);
    return composited;
}

bool QPsdQmlExporterPlugin::exportTo(const QPsdExporterTreeItemModel *model,  const QString &to, const ExportConfig &config) const
{
    if (!initializeExport(model, to, config, "images"_L1)) {
        return false;
    }

    m_blendCounter = 0;
    m_maskCounter = 0;
    m_adjustmentCounter = 0;
    m_satinCounter = 0;
    m_bevelCounter = 0;
    m_clipBaseIds.clear();
    m_needsBlendShader = false;
    m_needsAdjustmentShader = false;
    m_usedControls = false;
    m_innerGlowCounter = 0;
    m_innerShadowCounter = 0;
    m_needsInnerShadowShader = false;

    onBeforeExport(config);

    ImportData imports;
    imports.insert("QtQuick");
    m_diamondCounter = 0;
    m_outerGlowCounter = 0;
    m_outerGlowBlends.clear();
    m_needsOuterGlowShader = false;
    ExportData exports;

    Element window;
    window.type = "Item";
    window.properties.insert("width", canvasSize().width() * horizontalScale);
    window.properties.insert("height", canvasSize().height() * verticalScale);

    // The page background colour of a Figma document (only the Figma importer
    // sets it). The root is an Item, so a Rectangle filling it comes first.
    // The colour is read at export time, before the layers, to stay below them.
    const QColor canvasColor = model->canvasColor();
    if (canvasColor.isValid() && canvasColor.alpha() > 0) {
        Element background;
        background.type = "Rectangle";
        background.properties.insert("anchors.fill", "parent");
        background.properties.insert("color", u"\"%1\""_s.arg(canvasColor.name(QColor::HexArgb)));
        window.children.append(background);
    }

    // The merged image from the Image Data section (pre-composited by
    // Photoshop). Used only for a PSD without layers: the merged image is then
    // the document itself, not a rasterized stand-in for layers.
    auto appendMergedImage = [&]() {
        const QImage merged = model->guiLayerTreeItemModel()->mergedImage();
        if (merged.isNull())
            return;
        const QImage output = imageScaling
            ? merged.scaled(canvasSize().width() * horizontalScale, canvasSize().height() * verticalScale, Qt::KeepAspectRatio, Qt::SmoothTransformation)
            : merged;
        const QString name = imageStore.save("merged.png"_L1, output, "PNG");
        Element img;
        img.type = "Image";
        img.properties.insert("width", canvasSize().width() * horizontalScale);
        img.properties.insert("height", canvasSize().height() * verticalScale);
        img.properties.insert("x", 0);
        img.properties.insert("y", 0);
        img.properties.insert("source", u"\"images/%1\""_s.arg(name));
        img.properties.insert("fillMode", "Image.PreserveAspectFit");
        window.children.append(img);
    };

    for (int i = model->rowCount(QModelIndex {}) - 1; i >= 0; i--) {
        QModelIndex childIndex = model->index(i, 0, QModelIndex {});
        if (!traverseTree(childIndex, &window, &imports, &exports, std::nullopt))
            return false;
    }

    // Apply blend modes for root-level layers (same logic as inside outputFolder)
    applyBlendModes(&window, &imports);

    // A PSD without layers: its merged image is the whole document
    if (model->rowCount(QModelIndex {}) == 0 && window.children.isEmpty())
        appendMergedImage();

    // Expose artboard children as property aliases for external control (z, visible, etc.)
    // Only generate aliases for top-level artboard folders (identified by clip:true from outputFolder)
    for (const auto &child : std::as_const(window.children)) {
        // An id from an export hint is already exported (aliased by saveTo());
        // a second alias of the same name does not load.
        if (!child.id.isEmpty() && !exports.contains(child.id)
            && child.properties.value("clip"_L1) == QVariant(true))
            window.properties.insert(u"property alias %1"_s.arg(child.id), child.id);
    }

    if (!saveTo("MainWindow.ui", &window, imports, exports))
        return false;

    // Emit Theme.qml when the input carries design tokens (Figma Variables).
    // Pure documentation for now — generated layers still use baked values.
    // Wiring boundVariables onto fill / stroke / text colours is intentionally
    // a follow-up: this lets a designer hand off a token palette without
    // forcing every emitted property through a rebinding pass.
    const auto tokens = model->designTokens();
    if (!tokens.isEmpty()) {
        QFile theme(dir.absoluteFilePath(u"Theme.qml"_s));
        if (theme.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QTextStream out(&theme);
            writeLicenseHeader(out);
            out << "pragma Singleton\n";
            out << "import QtQuick\n\n";
            out << "QtObject {\n";
            for (auto it = tokens.constBegin(); it != tokens.constEnd(); ++it) {
                const auto &token = it.value();
                switch (token.type) {
                case QPsdExporterTreeItemModel::DesignToken::Color: {
                    const auto c = token.value.value<QColor>();
                    out << "    readonly property color " << it.key()
                        << ": \"" << c.name(QColor::HexArgb) << "\"\n";
                    break;
                }
                case QPsdExporterTreeItemModel::DesignToken::Number:
                    out << "    readonly property real " << it.key()
                        << ": " << token.value.toDouble() << "\n";
                    break;
                case QPsdExporterTreeItemModel::DesignToken::String:
                    out << "    readonly property string " << it.key()
                        << ": \"" << token.value.toString() << "\"\n";
                    break;
                case QPsdExporterTreeItemModel::DesignToken::Boolean:
                    out << "    readonly property bool " << it.key()
                        << ": " << (token.value.toBool() ? "true" : "false") << "\n";
                    break;
                }
            }
            out << "}\n";
            theme.close();
            // Singleton registration so consumers can `import \".\"; Theme.tokenName`.
            QFile qmldir(dir.absoluteFilePath(u"qmldir"_s));
            if (qmldir.open(QIODevice::WriteOnly | QIODevice::Text)) {
                QTextStream q(&qmldir);
                q << "singleton Theme 1.0 Theme.qml\n";
                qmldir.close();
            }
        }
    }

    onAfterExport(config);
    return true;
}

QPoint QPsdQmlExporterPlugin::artboardChildOffset(const QModelIndex &index) const
{
    // Merged layers are emitted under another parent; adjustRectForMerge
    // handles their position.
    if (model()->layerHint(index).type == QPsdExporterTreeItemModel::ExportHint::Merged)
        return {};
    const QModelIndex parentIndex = index.parent();
    if (!parentIndex.isValid() || parentIndex.parent().isValid())
        return {};
    const auto *parentItem = model()->layerItem(parentIndex);
    if (!parentItem || parentItem->type() != QPsdAbstractLayerItem::Folder)
        return {};
    const QRect artboardRect = static_cast<const QPsdFolderLayerItem *>(parentItem)->artboardRect();
    if (!artboardRect.isValid())
        return {};
    // computeBaseRect() places the top-level artboard element at its artboard
    // rect, but positions its children relative to the folder's own rect (or,
    // with makeCompact, to the bounding box of its children). In a Photoshop
    // file the artboard folder's rect is empty at (0, 0), so the children of
    // every artboard not at the document origin were shifted by the
    // artboard's position. Rebase them on the artboard rect.
    const QPoint childOrigin = makeCompact
        ? childrenRectMap.value(parentIndex).topLeft()
        : parentItem->rect().topLeft();
    return childOrigin - artboardRect.topLeft();
}

bool QPsdQmlExporterPlugin::outputBase(const QModelIndex &index, Element *element, ImportData *imports, QRect rectBounds) const
{
    const QPsdAbstractLayerItem *item = model()->layerItem(index);
    QRect rect;
    if (rectBounds.isEmpty()) {
        rect = computeBaseRect(index);
    } else {
        rect = rectBounds;
        if (makeCompact) {
            // makeCompact の場合、位置は indexRectMap から取得（親に対する相対座標）
            // rectBounds の位置補正（テキストの baseline-ascent 等）を保持する
            QRect compactRect = indexRectMap.value(index);
            QPoint delta = rectBounds.topLeft() - item->rect().topLeft();
            rect.moveTopLeft(compactRect.topLeft() + delta);
        } else if (index.parent().isValid()
                   && model()->layerHint(index).type != QPsdExporterTreeItemModel::ExportHint::Merged) {
            // rectBounds is in document coordinates; make it relative to
            // the parent element as computeBaseRect() does for the layer
            // rect, which every other child of the folder gets. A Photoshop
            // group's record rect is normally empty at (0, 0) (unchanged
            // output); positioned folders (Figma frames) placed their texts
            // at their document position inside the folder, i.e. shifted
            // by the folder's offset.
            if (const auto *parentItem = model()->layerItem(index.parent()))
                rect.translate(-parentItem->rect().topLeft());
        }
        rect = adjustRectForMerge(index, rect);
    }
    rect.translate(artboardChildOffset(index));

    // Check anchor mode hint
    const auto anchorMode = model()->layerHint(index).anchorMode;
    using AM = QPsdExporterTreeItemModel::ExportHint;
    if (anchorMode != AM::AnchorNone) {
        QSizeF parentSize;
        if (index.parent().isValid())
            parentSize = model()->rect(index.parent()).size();
        else
            parentSize = canvasSize();

        // Horizontal anchor
        switch (anchorMode) {
        case AM::AnchorTopLeft: case AM::AnchorLeft: case AM::AnchorBottomLeft:
            element->properties.insert("anchors.left", "parent.left");
            if (rect.x() != 0)
                element->properties.insert("anchors.leftMargin", rect.x() * horizontalScale);
            break;
        case AM::AnchorTop: case AM::AnchorCenter: case AM::AnchorBottom: {
            element->properties.insert("anchors.horizontalCenter", "parent.horizontalCenter");
            qreal off = rect.x() + rect.width() / 2.0 - parentSize.width() / 2.0;
            if (!qFuzzyIsNull(off))
                element->properties.insert("anchors.horizontalCenterOffset", off * horizontalScale);
            break; }
        case AM::AnchorTopRight: case AM::AnchorRight: case AM::AnchorBottomRight: {
            element->properties.insert("anchors.right", "parent.right");
            qreal m = parentSize.width() - rect.x() - rect.width();
            if (!qFuzzyIsNull(m))
                element->properties.insert("anchors.rightMargin", m * horizontalScale);
            break; }
        default: break;
        }

        // Vertical anchor
        switch (anchorMode) {
        case AM::AnchorTopLeft: case AM::AnchorTop: case AM::AnchorTopRight:
            element->properties.insert("anchors.top", "parent.top");
            if (rect.y() != 0)
                element->properties.insert("anchors.topMargin", rect.y() * verticalScale);
            break;
        case AM::AnchorLeft: case AM::AnchorCenter: case AM::AnchorRight: {
            element->properties.insert("anchors.verticalCenter", "parent.verticalCenter");
            qreal off = rect.y() + rect.height() / 2.0 - parentSize.height() / 2.0;
            if (!qFuzzyIsNull(off))
                element->properties.insert("anchors.verticalCenterOffset", off * verticalScale);
            break; }
        case AM::AnchorBottomLeft: case AM::AnchorBottom: case AM::AnchorBottomRight: {
            element->properties.insert("anchors.bottom", "parent.bottom");
            qreal m = parentSize.height() - rect.y() - rect.height();
            if (!qFuzzyIsNull(m))
                element->properties.insert("anchors.bottomMargin", m * verticalScale);
            break; }
        default: break;
        }

        element->properties.insert("width", rect.width() * horizontalScale);
        element->properties.insert("height", rect.height() * verticalScale);
    } else if (rect.isEmpty()) {
        element->properties.insert("anchors.fill", "parent");
    } else {
        // Figma constraints (per-axis resize behaviour). Only applied when no
        // explicit anchor hint is set and the parent has no Auto Layout
        // policy — Auto Layout supersedes constraints in Figma.
        const auto layerConstraints = item ? item->constraints()
                                           : QPsdAbstractLayerItem::Constraints{};
        bool useConstraints = layerConstraints.set;
        if (useConstraints && index.parent().isValid()) {
            if (const auto *parentItem = model()->layerItem(index.parent()))
                useConstraints = !parentItem->autoLayout().isValid();
        }
        if (useConstraints) {
            QSizeF parentSize;
            if (index.parent().isValid())
                parentSize = model()->rect(index.parent()).size();
            else
                parentSize = canvasSize();
            using C = QPsdAbstractLayerItem::Constraints;
            bool stretchH = false;
            bool stretchV = false;
            switch (layerConstraints.horizontal) {
            case C::Min: case C::Scale:
                element->properties.insert("anchors.left", "parent.left");
                if (rect.x() != 0)
                    element->properties.insert("anchors.leftMargin", rect.x() * horizontalScale);
                break;
            case C::Max: {
                element->properties.insert("anchors.right", "parent.right");
                const qreal m = parentSize.width() - rect.x() - rect.width();
                if (!qFuzzyIsNull(m))
                    element->properties.insert("anchors.rightMargin", m * horizontalScale);
                break; }
            case C::Center: {
                element->properties.insert("anchors.horizontalCenter", "parent.horizontalCenter");
                const qreal off = rect.x() + rect.width() / 2.0 - parentSize.width() / 2.0;
                if (!qFuzzyIsNull(off))
                    element->properties.insert("anchors.horizontalCenterOffset", off * horizontalScale);
                break; }
            case C::Stretch: {
                element->properties.insert("anchors.left", "parent.left");
                if (rect.x() != 0)
                    element->properties.insert("anchors.leftMargin", rect.x() * horizontalScale);
                element->properties.insert("anchors.right", "parent.right");
                const qreal m = parentSize.width() - rect.x() - rect.width();
                if (!qFuzzyIsNull(m))
                    element->properties.insert("anchors.rightMargin", m * horizontalScale);
                stretchH = true;
                break; }
            }
            switch (layerConstraints.vertical) {
            case C::Min: case C::Scale:
                element->properties.insert("anchors.top", "parent.top");
                if (rect.y() != 0)
                    element->properties.insert("anchors.topMargin", rect.y() * verticalScale);
                break;
            case C::Max: {
                element->properties.insert("anchors.bottom", "parent.bottom");
                const qreal m = parentSize.height() - rect.y() - rect.height();
                if (!qFuzzyIsNull(m))
                    element->properties.insert("anchors.bottomMargin", m * verticalScale);
                break; }
            case C::Center: {
                element->properties.insert("anchors.verticalCenter", "parent.verticalCenter");
                const qreal off = rect.y() + rect.height() / 2.0 - parentSize.height() / 2.0;
                if (!qFuzzyIsNull(off))
                    element->properties.insert("anchors.verticalCenterOffset", off * verticalScale);
                break; }
            case C::Stretch: {
                element->properties.insert("anchors.top", "parent.top");
                if (rect.y() != 0)
                    element->properties.insert("anchors.topMargin", rect.y() * verticalScale);
                element->properties.insert("anchors.bottom", "parent.bottom");
                const qreal m = parentSize.height() - rect.y() - rect.height();
                if (!qFuzzyIsNull(m))
                    element->properties.insert("anchors.bottomMargin", m * verticalScale);
                stretchV = true;
                break; }
            }
            // Two-edge stretch determines size from anchors; explicit width/
            // height would conflict. Single-edge or center anchors still need
            // an explicit size on the corresponding axis.
            if (!stretchH)
                element->properties.insert("width", rect.width() * horizontalScale);
            if (!stretchV)
                element->properties.insert("height", rect.height() * verticalScale);
        } else {
            outputRect(rect, element);
        }
    }

    if (auto opac = displayOpacity(item))
        element->properties.insert("opacity", *opac);

    if (effectMode() != NoGPU) {
        for (const auto &effect : item->effects()) {
            if (effect.canConvert<QPsdSofiEffect>()) {
                const auto sofi = effect.value<QPsdSofiEffect>();
                QColor color(sofi.nativeColor());
                // color.setAlphaF(sofi.opacity());
                const int overlayBlend = sofi.blendMode() == QPsdBlend::Mode::Normal
                    ? -1 : innerGlowBlendIndex(sofi.blendMode());
                // Normal, or a mode coloroverlay.frag expresses; the rest is reported
                if (sofi.blendMode() == QPsdBlend::Mode::Normal
                    || (overlayBlend >= 0 && effectMode() != Qt5Effects)) {
                    // override pixels in the image with the color and opacity
                    Element colorize;
                    if (effectMode() == Qt5Effects) {
                        imports->insert("Qt5Compat.GraphicalEffects as GE");
                        colorize.type = "GE.ColorOverlay";
                        colorize.properties.insert("color", u"\"%1\""_s.arg(color.name(QColor::HexArgb)));
                        colorize.properties.insert("opacity", sofi.opacity());
                    } else {
                        // MultiEffect.colorization would multiply the colour by
                        // the luminance of the pixel; a shader replaces the RGB
                        // and keeps the layer's alpha
                        colorize.type = "ShaderEffect";
                        colorize.properties.insert("fragmentShader", u"\"coloroverlay.frag.qsb\""_s);
                        colorize.properties.insert("property var source", u"null"_s);
                        colorize.properties.insert("property color overlayColor", u"\"%1\""_s.arg(color.name(QColor::HexRgb)));
                        colorize.properties.insert("property real overlayOpacity", sofi.opacity());
                        colorize.properties.insert("property int blendMode", overlayBlend);
                        m_needsColorOverlayShader = true;
                    }
                    element->layers.append(colorize);
                } else {
                    qWarning() << sofi.blendMode() << "not supported blend mode";
                }
            }
        }

        // Inner glow, drawn over the layer content (and its colour overlay)
        // before masks and the drop shadow
        applyInnerGlow(item, element);

        // Satin sits above the colour overlay and under the masks and the
        // drop shadow, as in Photoshop's layer style stack
        if (drawsSatin(item))
            element->layers.append(satinEffect(item));

        // The inner shadow is the topmost of the effects on the layer's
        // pixels: above the inner glow, satin and overlays
        applyInnerShadows(item, element, imports);

        // Shape layers: vmsk defines both pathInfo() and vectorMask() from the same data,
        // so the Shape element already clips to the path — skip the redundant mask.
        const bool isShapeLayer = dynamic_cast<const QPsdShapeLayerItem *>(item) != nullptr;
        const auto mask = item->vectorMask();
        // Bevel and emboss shades the layer's pixels above its other effects
        // and under the masks and the drop shadow
        applyBevel(item, element);
        if (mask.type != QPsdAbstractLayerItem::PathInfo::None && !isShapeLayer) {
            // The mask of a layer other than a shape is a hard clip: its
            // feather is not drawn
            if (item->vectorMaskFeather() > 0)
                reportUnsupported(item, u"vector mask feather"_s);
            // Simple filled rectangle with no radius → use clip: true (lightweight)
            const bool filled = (mask.rect.topLeft() == QPointF(0, 0) && mask.rect.size() == item->rect().size());
            if (filled && mask.type == QPsdAbstractLayerItem::PathInfo::Rectangle && mask.radius <= 0) {
                element->properties.insert("clip"_L1, true);
                // clip shows nothing outside the mask
                if (item->vectorMaskDensity() < 255)
                    reportUnsupported(item, u"vector mask density"_s);
            } else if (effectMode() == Qt5Effects) {
                // OpacityMask hides everything outside the mask
                if (item->vectorMaskDensity() < 255)
                    reportUnsupported(item, u"vector mask density"_s);
                imports->insert("Qt5Compat.GraphicalEffects as GE");
                Element effect;
                effect.type = "GE.OpacityMask";
                switch (mask.type) {
                case QPsdAbstractLayerItem::PathInfo::Rectangle:
                case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: {
                    Element maskSource;
                    Element rectangle;
                    if (!filled) {
                        maskSource.type = "maskSource: Item";
                        maskSource.properties.insert("width", item->rect().width() * horizontalScale);
                        maskSource.properties.insert("height", item->rect().height() * verticalScale);
                        rectangle.type = "Rectangle";
                    } else {
                        rectangle.type = "maskSource: Rectangle";
                    }
                    if (mask.radius > 0)
                        rectangle.properties.insert("radius", mask.radius * unitScale);
                    outputRect(mask.rect, &rectangle);
                    if (!filled) {
                        maskSource.children.append(rectangle);
                        effect.children.append(maskSource);
                    } else {
                        effect.children.append(rectangle);
                    }
                    break; }
                case QPsdAbstractLayerItem::PathInfo::Path: {
                    imports->insert("QtQuick.Shapes");
                    Element maskSource;
                    maskSource.type = "maskSource: Shape";
                    Element shapePath;
                    shapePath.type = "ShapePath";
                    if (!outputPath(mask.path, &shapePath))
                        return false;
                    maskSource.children.append(shapePath);
                    effect.children.append(maskSource);
                    break; }
                }
                element->layers.append(effect);
            } else {
                // MultiEffect: maskSource must be a separate Item with
                // visible:false and layer.enabled:true to work correctly
                imports->insert("QtQuick.Effects");
                const QString maskId = u"_vmask_%1"_s.arg(m_maskCounter++);

                Element maskItem;
                maskItem.properties.insert(u"visible"_s, false);
                maskItem.properties.insert(u"layer.enabled"_s, true);

                switch (mask.type) {
                case QPsdAbstractLayerItem::PathInfo::Rectangle:
                case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: {
                    if (!filled) {
                        maskItem.type = "Item";
                        maskItem.id = maskId;
                        maskItem.properties.insert("width", item->rect().width() * horizontalScale);
                        maskItem.properties.insert("height", item->rect().height() * verticalScale);
                        Element rectangle;
                        rectangle.type = "Rectangle";
                        if (mask.radius > 0)
                            rectangle.properties.insert("radius", mask.radius * unitScale);
                        outputRect(mask.rect, &rectangle);
                        maskItem.children.append(rectangle);
                    } else {
                        maskItem.type = "Rectangle";
                        maskItem.id = maskId;
                        if (mask.radius > 0)
                            maskItem.properties.insert("radius", mask.radius * unitScale);
                        outputRect(mask.rect, &maskItem);
                    }
                    break; }
                case QPsdAbstractLayerItem::PathInfo::Path: {
                    imports->insert("QtQuick.Shapes");
                    maskItem.type = "Shape";
                    maskItem.id = maskId;
                    Element shapePath;
                    shapePath.type = "ShapePath";
                    if (!outputPath(mask.path, &shapePath))
                        return false;
                    maskItem.children.append(shapePath);
                    break; }
                }

                // Below full density Photoshop shows the layer outside the
                // vector mask at (255 - density) / 255: the mask source gets
                // a full-size layer of that alpha underneath the mask shape.
                if (item->vectorMaskDensity() < 255) {
                    Element wrapper;
                    wrapper.type = "Item";
                    wrapper.id = maskId;
                    wrapper.properties.insert(u"visible"_s, false);
                    wrapper.properties.insert(u"layer.enabled"_s, true);
                    wrapper.properties.insert("width", item->rect().width() * horizontalScale);
                    wrapper.properties.insert("height", item->rect().height() * verticalScale);
                    Element outside;
                    outside.type = "Rectangle";
                    outside.properties.insert("color", "\"white\"");
                    outside.properties.insert("opacity", (255 - item->vectorMaskDensity()) / 255.0);
                    outside.properties.insert("width", item->rect().width() * horizontalScale);
                    outside.properties.insert("height", item->rect().height() * verticalScale);
                    maskItem.id.clear();
                    maskItem.properties.remove(u"visible"_s);
                    maskItem.properties.remove(u"layer.enabled"_s);
                    wrapper.children.append(outside);
                    wrapper.children.append(maskItem);
                    maskItem = wrapper;
                }

                element->children.prepend(maskItem);

                Element effect;
                effect.type = "MultiEffect";
                effect.properties.insert("maskEnabled", true);
                effect.properties.insert("maskSource", maskId);
                element->layers.append(effect);
            }
        }

        const auto dropShadowMap = item->dropShadow();
        auto shadow = parseDropShadow(dropShadowMap);
        // With "Transparency Shapes Layer" off (tsly 0) the effect shape is
        // the full canvas, so a drop shadow the layer knocks out is covered
        // everywhere and nothing of it shows (as QPsdView does)
        if (shadow && dropShadowMap.value("layerConceals"_L1).toBool(true)
            && !item->transparencyShapesLayer())
            shadow.reset();
        if (shadow) {
            Element effect;
            // "Use Global Light" takes the document's angle instead of the
            // effect's own one
            if (dropShadowMap.value("useGlobalLight"_L1).toBool()) {
                if (const auto *guiModel = model()->guiLayerTreeItemModel())
                    shadow->angleRad = qDegreesToRadians(guiModel->globalLightAngle());
            }
            // The light comes from the angle and the shadow falls away from
            // it: (-cos a * d, sin a * d), as QPsdView draws it
            const auto offset = dropShadowOffset(*shadow, true) * unitScale;
            if (effectMode() == Qt5Effects) {
                imports->insert("Qt5Compat.GraphicalEffects as GE");
                effect.type = "GE.DropShadow";
                effect.properties.insert("color", colorOrBinding(item, u"dropShadow.color"_s, shadow->color, imports));
                effect.properties.insert("horizontalOffset", offset.x());
                effect.properties.insert("verticalOffset", offset.y());
                effect.properties.insert("spread", shadow->spread * unitScale);
                effect.properties.insert("radius", shadow->blur * unitScale);
            } else {
                imports->insert("QtQuick.Effects");
                effect.type = "MultiEffect";
                effect.properties.insert("shadowEnabled", true);
                effect.properties.insert("shadowColor", colorOrBinding(item, u"dropShadow.color"_s, shadow->color, imports));
                effect.properties.insert("shadowHorizontalOffset", offset.x());
                effect.properties.insert("shadowVerticalOffset", offset.y());
                // shadowBlur is relative to blurMax (0..1). Photoshop's size is
                // the extent of the soft edge, which spans 2 * size of blur
                const qreal blurExtent = 2.0 * shadow->blur * unitScale;
                const int blurMax = std::max(64, int(std::ceil(blurExtent)));
                effect.properties.insert("blurMax", blurMax);
                effect.properties.insert("shadowBlur", std::clamp(blurExtent / blurMax, 0.0, 1.0));
                // The opacity is already in the colour's alpha
                effect.properties.insert("shadowOpacity", 1.0);
            }
            element->layers.append(effect);
        }
    } else {
        // NoGPU (and Qt for MCUs) draws no effects and no masks: the vector
        // mask of a layer other than a shape (whose path is its geometry)
        // is left out. Effects are reported by reportUnsupportedEffects().
        const auto mask = item->vectorMask();
        if (mask.type != QPsdAbstractLayerItem::PathInfo::None
            && !dynamic_cast<const QPsdShapeLayerItem *>(item)) {
            reportUnsupported(item, u"vector mask"_s);
        }
    }

    return true;
}

bool QPsdQmlExporterPlugin::outputRect(const QRectF &rect, Element *element, bool skipEmpty) const
{
    element->properties.insert("x", rect.x() * horizontalScale);
    element->properties.insert("y", rect.y() * verticalScale);
    if (rect.isEmpty() && skipEmpty)
        return true;
    element->properties.insert("width", rect.width() * horizontalScale);
    element->properties.insert("height", rect.height() * verticalScale);
    return true;
}

bool QPsdQmlExporterPlugin::outputPath(const QPainterPath &path, Element *element) const
{
    switch (path.fillRule()) {
    case Qt::OddEvenFill:
        element->properties.insert("fillRule", "ShapePath.OddEvenFill");
        break;
    case Qt::WindingFill:
        element->properties.insert("fillRule", "ShapePath.WindingFill");
        break;
    }

    const auto commands = pathToCommands(path, horizontalScale, verticalScale);
    for (const auto &cmd : commands) {
        switch (cmd.type) {
        case PathCommand::MoveTo: {
            Element pathMove;
            pathMove.type = "PathMove";
            pathMove.properties.insert("x", cmd.x);
            pathMove.properties.insert("y", cmd.y);
            element->children.append(pathMove);
            break; }
        case PathCommand::LineTo: {
            Element pathLine;
            pathLine.type = "PathLine";
            pathLine.properties.insert("x", cmd.x);
            pathLine.properties.insert("y", cmd.y);
            element->children.append(pathLine);
            break; }
        case PathCommand::CubicTo: {
            Element pathCubic;
            pathCubic.type = "PathCubic";
            pathCubic.properties.insert("control1X", cmd.c1x);
            pathCubic.properties.insert("control1Y", cmd.c1y);
            pathCubic.properties.insert("control2X", cmd.c2x);
            pathCubic.properties.insert("control2Y", cmd.c2y);
            pathCubic.properties.insert("x", cmd.x);
            pathCubic.properties.insert("y", cmd.y);
            element->children.append(pathCubic);
            break; }
        case PathCommand::Close:
            break;
        }
    }
    return true;
}

namespace {
// Photoshop stores a group's blend mode in its section divider; the layer
// record of a pass-through group may still say Normal.
bool isPassThroughFolder(const QPsdAbstractLayerItem *item)
{
    if (!item || item->type() != QPsdAbstractLayerItem::Folder)
        return false;
    const auto ali = item->record().additionalLayerInformation();
    QByteArray dividerKey;
    if (ali.contains("lsct"))
        dividerKey = "lsct";
    else if (ali.contains("lsdk"))
        dividerKey = "lsdk";
    if (!dividerKey.isEmpty())
        return ali.value(dividerKey).value<QPsdSectionDividerSetting>().key() == QPsdBlend::PassThrough;
    return item->record().blendMode() == QPsdBlend::PassThrough;
}

// A pass-through group composites its layers directly onto what lies below
// the group. applyBlendModes() resolves a blend against the siblings that
// precede the layer in the same element, so a blended layer inside the
// group's own Item would blend against nothing. When the group's Item adds
// nothing itself (it fills its parent and has no id, opacity, visibility,
// mask or effect) and holds a blended layer, its children are emitted into
// the parent instead, where the real background is accumulated.
bool inlinesIntoParent(const QPsdAbstractLayerItem *item, const QPsdQmlExporterPlugin::Element &element)
{
    if (!isPassThroughFolder(item) || !item->layerMask().isNull())
        return false;
    if (static_cast<const QPsdFolderLayerItem *>(item)->autoLayout().isValid())
        return false;
    if (element.type != "Item"_L1 || !element.id.isEmpty() || !element.layers.isEmpty())
        return false;
    if (element.properties.size() != 1
        || element.properties.value("anchors.fill"_L1).toString() != "parent"_L1)
        return false;
    for (const auto &child : element.children) {
        if (child.properties.contains("property string blendMode"_L1))
            return true;
    }
    return false;
}

// The folder of the component master named name (componentName(), set by
// the Figma importer on a COMPONENT), depth first
QModelIndex componentMaster(const QPsdExporterTreeItemModel *model, const QString &name,
                            const QModelIndex &parent = {})
{
    for (int i = 0; i < model->rowCount(parent); ++i) {
        const QModelIndex index = model->index(i, 0, parent);
        const auto *item = model->layerItem(index);
        if (!item || item->type() != QPsdAbstractLayerItem::Folder)
            continue;
        if (item->componentName() == name)
            return index;
        const QModelIndex found = componentMaster(model, name, index);
        if (found.isValid())
            return found;
    }
    return {};
}

// Whether the master of component name is written as its own name.ui.qml:
// only then may an instance refer to the type name. Without a Component
// hint on the master (e.g. an import with no export hints) the type does
// not exist and the instance draws the content itself.
bool componentFileWritten(const QPsdExporterTreeItemModel *model, const QString &name)
{
    const QModelIndex master = componentMaster(model, name);
    if (!master.isValid())
        return false;
    const auto hint = model->layerHint(master);
    if (hint.type != QPsdExporterTreeItemModel::ExportHint::Component || hint.componentName != name)
        return false;
    for (QModelIndex up = master.parent(); up.isValid(); up = up.parent()) {
        const auto type = model->layerHint(up).type;
        if (type == QPsdExporterTreeItemModel::ExportHint::Skip
            || type == QPsdExporterTreeItemModel::ExportHint::Merged)
            return false;
    }
    return true;
}
} // namespace

bool QPsdQmlExporterPlugin::outputFolder(const QModelIndex &folderIndex, Element *element, ImportData *imports, ExportData *exports, QPsdBlend::Mode groupBlendMode) const
{
    const QPsdAbstractLayerItem *item = model()->layerItem(folderIndex);
    const QPsdFolderLayerItem *folder = dynamic_cast<const QPsdFolderLayerItem *>(item);
    element->type = "Item";
    if (!outputBase(folderIndex, element, imports))
        return false;
    // Effects of the group that an Item does not draw (stroke, glows,
    // satin, bevel, gradient overlay, ...) are left out and reported
    reportUnsupportedEffects(item);

    // Top-level artboard folders: use clip: true instead of MultiEffect mask.
    // MultiEffect mask + layer.enabled + blend ShaderEffects inside = blank rendering.
    // A rounded or path clip (a Figma frame or component with clipsContent
    // and a corner radius, e.g. a circle) is part of the design though: keep
    // its mask so the content is cut to the outline, and clip to the box too
    // (clip: true also marks the artboard for the property aliases of
    // exportTo()).
    if (!folderIndex.parent().isValid() && folder && folder->artboardRect().isValid()) {
        if (!element->layers.isEmpty()) {
            const auto mask = item->vectorMask();
            const bool shapedClip =
                (mask.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle && mask.radius > 0)
                || mask.type == QPsdAbstractLayerItem::PathInfo::Path;
            if (!shapedClip) {
                // The effects outputBase() gave the artboard go with them
                for (const auto &layer : std::as_const(element->layers)) {
                    if (layer.properties.contains("shadowEnabled"_L1) || layer.type == "GE.DropShadow"_L1)
                        reportUnsupported(item, u"drop shadow effect"_s);
                    else if (isColorOverlayEffect(layer))
                        reportUnsupported(item, u"color overlay effect"_s);
                    else if (isInnerGlowEffect(layer))
                        reportUnsupported(item, u"inner glow effect"_s);
                    else if (isInnerShadowEffect(layer))
                        reportUnsupported(item, u"inner shadow effect"_s);
                }
                element->layers.clear();
            }
            if (!element->properties.contains("clip"_L1))
                element->properties.insert("clip"_L1, true);
        }
        // Generate id from artboard name for property alias access
        if (element->id.isEmpty()) {
            const auto artboardId = toLowerCamelCase(item->name());
            if (!artboardId.isEmpty())
                element->id = artboardId;
        }
    }

    // Determine the blend mode to propagate to children
    const auto folderBlendMode = item->record().blendMode();
    QPsdBlend::Mode nextGroupBlendMode = groupBlendMode;
    if (folderBlendMode != QPsdBlend::PassThrough && folderBlendMode != QPsdBlend::Normal && folderBlendMode != QPsdBlend::Invalid) {
        nextGroupBlendMode = folderBlendMode;
        if (effectMode() == NoGPU) {
            // No blend shader: the group is drawn Normal
            reportUnsupported(item, u"group blend mode %1"_s.arg(blendModeName(folderBlendMode)));
        } else {
            // Enable layer compositing so the group renders as a unit
            enableLayer(element);
            const auto modeStr = blendModeString(folderBlendMode);
            if (!modeStr.isEmpty())
                element->properties.insert("property string blendMode", u"\"%1\""_s.arg(modeStr));
        }
    }

    if (folder->artboardRect().isValid() && folder->artboardBackground() != Qt::transparent) {
        Element artboard;
        artboard.type = "Rectangle";
        QRect bgRect(QPoint(0, 0), folder->artboardRect().size());
        outputRect(bgRect, &artboard);
        artboard.properties.insert("color", u"\"%1\""_s.arg(folder->artboardBackground().name(QColor::HexArgb)));
        element->children.append(artboard);
    }

    // A Figma INSTANCE that draws exactly its master keeps no children, only
    // a reference to the master (referencedComponent). When the master is
    // not written as its own .ui.qml (traverseTree() refers to the type only
    // then), the instance draws the master's content inline: its background
    // and its children, placed relative to the master as they are relative
    // to the instance. The copy gets no export ids (they would repeat the
    // master's). The instance's own geometry, opacity and clip stay above.
    QModelIndex contentIndex = folderIndex;
    if (!item->referencedComponent().isEmpty() && model()->rowCount(folderIndex) == 0) {
        const QModelIndex master = componentMaster(model(), item->referencedComponent());
        if (!master.isValid()) {
            reportUnsupported(item, u"instance content (component %1 is not in the document)"_s
                                        .arg(item->referencedComponent()));
        } else {
            contentIndex = master;
            const auto *masterFolder = dynamic_cast<const QPsdFolderLayerItem *>(model()->layerItem(master));
            if (masterFolder && masterFolder->artboardRect().isValid()
                && masterFolder->artboardBackground() != Qt::transparent) {
                Element background;
                background.type = "Rectangle";
                outputRect(QRect(QPoint(0, 0), item->rect().size()), &background);
                background.properties.insert("color", u"\"%1\""_s.arg(masterFolder->artboardBackground().name(QColor::HexArgb)));
                element->children.append(background);
            }
        }
    }
    if (contentIndex != folderIndex)
        ++m_inlinedInstanceDepth;
    const auto leaveInlinedInstance = qScopeGuard([&] {
        if (contentIndex != folderIndex)
            --m_inlinedInstanceDepth;
    });

    // Pattern fill layers are folders with PtFl data but no children
    if (model()->rowCount(folderIndex) == 0) {
    const auto ali = item->record().additionalLayerInformation();
    if (ali.contains("PtFl")) {
        const QPsdPatternFill patternFill(ali.value("PtFl").value<QPsdDescriptor>());
        const qreal patternScale = patternFill.scale() / 100.0;

        auto *guiModel = static_cast<const QPsdExporterTreeItemModel *>(model())->guiLayerTreeItemModel();
        QImage patternImage = guiModel ? guiModel->patternImage(patternFill.patternID()) : QImage();
        if (!patternImage.isNull()) {
            if (patternScale != 1.0 && patternScale > 0) {
                patternImage = patternImage.scaled(
                    qRound(patternImage.width() * patternScale),
                    qRound(patternImage.height() * patternScale),
                    Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            }
            QBrush brush(patternImage);
            // Photoshop anchors the tiling at the document origin and turns
            // it counterclockwise by the angle, as QPsdView does.
            const QTransform transform = patternFill.brushTransform(-QPointF(item->rect().topLeft()));
            if (!transform.isIdentity())
                brush.setTransform(transform);

            QImage rendered(item->rect().size(), QImage::Format_ARGB32);
            rendered.fill(Qt::transparent);
            QPainter painter(&rendered);
            painter.setPen(Qt::NoPen);
            painter.setBrush(brush);
            painter.drawRect(rendered.rect());
            painter.end();

            const QString name = imageStore.save(imageFileName(item->name(), "PNG"_L1), rendered, "PNG");
            if (!name.isEmpty()) {
                element->type = "Image";
                element->properties.insert("source", u"\"images/%1\""_s.arg(name));
                element->properties.insert("fillMode", "Image.PreserveAspectFit");
            }
        }
    }
    }

    // Which elements each child row produced (for Auto Layout below)
    struct RowSpan { int row; qsizetype first; qsizetype count; };
    QList<RowSpan> rowSpans;
    for (int i = model()->rowCount(contentIndex) - 1; i >= 0; i--) {
        QModelIndex childIndex = model()->index(i, 0, contentIndex);
        const qsizetype before = element->children.size();
        if (!traverseTree(childIndex, element, imports, exports, std::nullopt, nextGroupBlendMode))
            return false;
        rowSpans.append({ i, before, element->children.size() - before });
    }
    // The spans stay valid only while the blend and mask handling below
    // leaves the list of children as it is.
    const auto childSignature = [](const QList<Element> &children) {
        QStringList signature;
        for (const auto &c : children)
            signature.append(c.type + u'#' + c.id);
        return signature;
    };
    const QStringList traversedChildren = folder && folder->autoLayout().isValid()
        ? childSignature(element->children) : QStringList();
    // The children of an inlined pass-through group are blended by the
    // parent (traverseTree() does the inlining for embedded folders only)
    const bool inlined = effectMode() != NoGPU
        && model()->layerHint(folderIndex).type == QPsdExporterTreeItemModel::ExportHint::Embed
        && inlinesIntoParent(item, *element);
    if (effectMode() != NoGPU && !inlined) {
        resolveOuterGlows(folderIndex, element, imports);
        applyBlendModes(element, imports);
    }

    // Fix cross-group blend: Figma frame fills (_imgbg) are at the frame level,
    // but blend-mode layers may be inside a sub-frame. The blend background in
    // the sub-frame won't include the image because they're at different levels.
    // Move preceding image siblings into the sub-group's _blend_bg element.
    if (effectMode() != NoGPU && !inlined) {
        // Find the first Image element in an element tree (nullptr if none)
        std::function<Element *(Element &)> findImage = [&](Element &el) -> Element * {
            if (el.type == "Image"_L1) return &el;
            for (auto &c : el.children)
                if (auto *found = findImage(c))
                    return found;
            return nullptr;
        };
        // Find the deepest _blend_bg_ that has no Image descendants
        std::function<Element *(Element &)> findEmptyBlendBg = [&](Element &el) -> Element * {
            for (auto &c : el.children) {
                if (auto *found = findEmptyBlendBg(c))
                    return found;
                if (c.id.startsWith("_blend_bg_"_L1) && !findImage(c))
                    return &c;
            }
            return nullptr;
        };
        // Apply fix recursively at all nesting levels
        std::function<void(Element &)> fixCrossGroupBlend = [&](Element &parent) {
            for (int i = 0; i < parent.children.size(); i++) {
                if (parent.children[i].type != "Item"_L1) continue;
                Element *blendBg = findEmptyBlendBg(parent.children[i]);
                if (!blendBg) continue;
                bool found = false;
                // First pass: move a non-blend Image sibling into the empty blend_bg
                for (int j = 0; j < i; j++) {
                    auto &candidate = parent.children[j];
                    if (findImage(candidate)
                        && !candidate.id.startsWith("_blend_bg_"_L1)
                        && !candidate.id.startsWith("_blend_fg_"_L1)
                        && !candidate.id.startsWith("_glow_bg_"_L1)) {
                        Element img = parent.children.takeAt(j);
                        i--;
                        // Re-fetch: takeAt shifted indices, invalidating the old pointer
                        blendBg = findEmptyBlendBg(parent.children[i]);
                        if (blendBg)
                            blendBg->children.prepend(img);
                        found = true;
                        break;
                    }
                }
                // Second pass: if no standalone image found, clone from a sibling blend_bg
                if (!found) {
                    for (int j = 0; j < i; j++) {
                        if (!parent.children[j].id.startsWith("_blend_bg_"_L1))
                            continue;
                        Element *srcImg = findImage(parent.children[j]);
                        if (srcImg) {
                            blendBg->children.prepend(*srcImg);
                            break;
                        }
                    }
                }
            }
            for (auto &child : parent.children)
                if (child.type == "Item"_L1)
                    fixCrossGroupBlend(child);
        };
        fixCrossGroupBlend(*element);
    }

    // When mask effect (layers) coexists with blend compositing (ShaderEffect children
    // from applyBlendModes) or explicit layer.enabled (from blend mode), wrap children
    // in an inner Item. The serialization always adds layer.enabled when layers exist,
    // and layer.enabled + layer.effect: MultiEffect { maskEnabled } on the same Item
    // that contains ShaderEffect blend children causes blank rendering.
    // The software guard of an inner glow or shadow belongs to the
    // layer.effect: it stays on this element and is no reason to wrap.
    if (!element->layers.isEmpty()) {
        const bool guarded = hasSoftwareGuard(*element);
        const bool composited = element->properties.contains("property string blendMode"_L1)
            || (!guarded && element->properties.contains("layer.enabled"_L1));
        bool needsWrapping = composited;
        if (!needsWrapping) {
            for (const auto &child : std::as_const(element->children)) {
                if (child.type == "ShaderEffect"_L1) {
                    needsWrapping = true;
                    break;
                }
            }
        }
        if (needsWrapping) {
            Element inner;
            inner.type = "Item"_L1;
            inner.properties.insert("anchors.fill"_L1, "parent"_L1);
            if (composited)
                inner.properties.insert("layer.enabled"_L1, true);
            if (!guarded)
                element->properties.remove("layer.enabled"_L1);
            if (element->properties.contains("property string blendMode"_L1))
                inner.properties.insert("property string blendMode"_L1, element->properties.take("property string blendMode"_L1));
            inner.children = element->children;
            element->children.clear();
            element->children.append(inner);
        }
    }

    // Auto Layout: if the folder carries a Figma Auto Layout policy and the
    // target supports FlexboxLayout, wrap the traversed children in a
    // FlexboxLayout child element. Children added before traversal (artboard
    // background / pattern fill / blend wrappers) stay as direct siblings so
    // their absolute geometry is preserved.
    const auto autoLayout = folder ? folder->autoLayout() : QPsdAbstractLayerItem::AutoLayout{};
    if (autoLayout.isValid() && supportsFlexbox()) {
        using AL = QPsdAbstractLayerItem::AutoLayout;
        QList<Element> participants;
        QList<std::optional<QPsdAbstractLayerItem::AutoLayoutChild>> participantLayout;
        QList<Element> retained;
        const int rowCount = model()->rowCount(contentIndex);
        // The importer marks every child the layout places (autoLayoutChild
        // is set); the frame's synthetic fill layers ("<frame> background")
        // are not, and stay behind the layout at their own geometry.
        // traverseTree() went from the last row to the first, which is the
        // Figma children[] order, i.e. the layout order.
        bool anyLaidOut = false;
        for (const auto &span : std::as_const(rowSpans)) {
            const auto *childItem = model()->layerItem(model()->index(span.row, 0, contentIndex));
            anyLaidOut = anyLaidOut || (childItem && childItem->autoLayoutChild().set);
        }
        if (anyLaidOut && childSignature(element->children) == traversedChildren) {
            qsizetype next = 0;
            for (const auto &span : std::as_const(rowSpans)) {
                for (; next < span.first; ++next)
                    retained.append(element->children.at(next));
                const auto *childItem = model()->layerItem(model()->index(span.row, 0, contentIndex));
                const bool laidOut = childItem && childItem->autoLayoutChild().set;
                for (qsizetype k = 0; k < span.count; ++k, ++next) {
                    if (laidOut) {
                        participants.append(element->children.at(next));
                        participantLayout.append(childItem->autoLayoutChild());
                    } else {
                        retained.append(element->children.at(next));
                    }
                }
            }
            for (; next < element->children.size(); ++next)
                retained.append(element->children.at(next));
        } else {
            for (auto &c : element->children) {
                const bool synthetic =
                    c.id.startsWith(u"_blend_"_s)
                    || c.id.startsWith(u"_mask_"_s)
                    || (c.id.isEmpty() && (c.type == u"Rectangle"_s || c.type == u"Image"_s)
                        && c.properties.contains(u"color"_s) == false
                        && !c.properties.contains(u"radius"_s));
                if (synthetic) {
                    retained.append(c);
                } else {
                    participants.append(c);
                    participantLayout.append(std::nullopt);
                }
            }
        }
        // If nothing was classified as a participant the heuristic missed; do
        // not wrap to avoid losing children.
        if (!participants.isEmpty()) {
            imports->insert(u"QtQuick.Layouts"_s);

            Element flex;
            flex.type = u"FlexboxLayout"_s;
            flex.properties.insert(u"anchors.fill"_s, u"parent"_s);
            if (autoLayout.paddingLeft != 0)
                flex.properties.insert(u"anchors.leftMargin"_s, autoLayout.paddingLeft * horizontalScale);
            if (autoLayout.paddingTop != 0)
                flex.properties.insert(u"anchors.topMargin"_s, autoLayout.paddingTop * verticalScale);
            if (autoLayout.paddingRight != 0)
                flex.properties.insert(u"anchors.rightMargin"_s, autoLayout.paddingRight * horizontalScale);
            if (autoLayout.paddingBottom != 0)
                flex.properties.insert(u"anchors.bottomMargin"_s, autoLayout.paddingBottom * verticalScale);
            flex.properties.insert(u"direction"_s,
                autoLayout.direction == AL::Row
                    ? u"FlexboxLayout.Row"_s
                    : u"FlexboxLayout.Column"_s);
            if (autoLayout.itemSpacing != 0)
                flex.properties.insert(u"gap"_s, autoLayout.itemSpacing * horizontalScale);

            auto justifyString = [](AL::Align a) {
                switch (a) {
                case AL::Center: return u"FlexboxLayout.JustifyCenter"_s;
                case AL::Max: return u"FlexboxLayout.JustifyEnd"_s;
                case AL::SpaceBetween: return u"FlexboxLayout.JustifySpaceBetween"_s;
                default: return u"FlexboxLayout.JustifyStart"_s;
                }
            };
            auto alignString = [](AL::Align a) {
                switch (a) {
                case AL::Center: return u"FlexboxLayout.AlignCenter"_s;
                case AL::Max: return u"FlexboxLayout.AlignEnd"_s;
                case AL::Baseline: return u"FlexboxLayout.AlignBaseline"_s;
                default: return u"FlexboxLayout.AlignStart"_s;
                }
            };
            if (autoLayout.primaryAxisAlign != AL::Min)
                flex.properties.insert(u"justifyContent"_s, justifyString(autoLayout.primaryAxisAlign));
            if (autoLayout.counterAxisAlign != AL::Min)
                flex.properties.insert(u"alignItems"_s, alignString(autoLayout.counterAxisAlign));

            // traverseTree() appended the children from the last model row
            // to the first: the importer stores Figma's children[] reversed,
            // so this already is the layout order (no reversal).
            for (int idx = 0; idx < participants.size(); ++idx) {
                auto &c = participants[idx];
                static const QStringList stripped = {
                    u"x"_s, u"y"_s,
                    u"anchors.fill"_s, u"anchors.centerIn"_s,
                    u"anchors.left"_s, u"anchors.right"_s, u"anchors.top"_s, u"anchors.bottom"_s,
                    u"anchors.horizontalCenter"_s, u"anchors.verticalCenter"_s,
                    u"anchors.leftMargin"_s, u"anchors.rightMargin"_s,
                    u"anchors.topMargin"_s, u"anchors.bottomMargin"_s,
                    u"anchors.horizontalCenterOffset"_s, u"anchors.verticalCenterOffset"_s,
                };
                for (const auto &k : stripped)
                    c.properties.remove(k);

                QPsdAbstractLayerItem::AutoLayoutChild alc;
                const QModelIndex childIndex = model()->index(rowCount - 1 - idx, 0, contentIndex);
                if (participantLayout.value(idx).has_value()) {
                    alc = *participantLayout.at(idx);
                } else if (childIndex.isValid()) {
                    if (const auto *childItem = model()->layerItem(childIndex))
                        alc = childItem->autoLayoutChild();
                }

                const bool isRow = autoLayout.direction == AL::Row;
                const bool fillW = alc.horizontal == AL::Fill
                    || (isRow && alc.grow > 0)
                    || (!isRow && alc.stretchSelf);
                const bool fillH = alc.vertical == AL::Fill
                    || (!isRow && alc.grow > 0)
                    || (isRow && alc.stretchSelf);
                if (fillW)
                    c.properties.insert(u"Layout.fillWidth"_s, true);
                if (fillH)
                    c.properties.insert(u"Layout.fillHeight"_s, true);
                // Keep width/height as preferred size. Stripping them when
                // sizing == HUG can leave wrapper Items with zero implicit
                // size, collapsing the cell. Figma's baked size is still the
                // intent.
                if (alc.stretchSelf && !fillH && !fillW)
                    c.properties.insert(u"FlexboxLayout.alignSelf"_s, u"FlexboxLayout.AlignStretch"_s);
            }

            flex.children = participants;
            element->children = retained;
            element->children.append(flex);
        }
    }

    return true;
}

void QPsdQmlExporterPlugin::applyBlendModes(Element *element, ImportData *imports) const
{
    // Check if any child has a blend mode
    bool hasBlend = false;
    for (const auto &child : std::as_const(element->children)) {
        if (child.properties.contains(u"property string blendMode"_s)) {
            hasBlend = true;
            break;
        }
    }
    if (!hasBlend) return;

    QList<Element> accumulated;

    for (auto &child : element->children) {
        if (child.properties.contains(u"property string blendMode"_s)) {
            if (child.id.startsWith(outerGlowPrefix)) {
                blendOuterGlow(child, &accumulated);
                continue;
            }
            QString mode = child.properties.take(u"property string blendMode"_s).toString();
            mode.remove(u'"');

            if (effectMode() == Qt5Effects) {
                imports->insert(u"Qt5Compat.GraphicalEffects as GE"_s);

                // Wrap accumulated children as background source
                // (layer effects stay on the elements in both sources)
                Element bgItem;
                bgItem.type = u"Item"_s;
                bgItem.id = u"_blend_bg_%1"_s.arg(m_blendCounter);
                bgItem.properties.insert(u"anchors.fill"_s, u"parent"_s);
                bgItem.properties.insert(u"layer.enabled"_s, true);
                bgItem.properties.insert(u"visible"_s, true);
                bgItem.properties.insert(u"opacity"_s, 0);
                bgItem.children = accumulated;

                // Wrap blend-mode child as foreground source
                Element fgItem;
                fgItem.type = u"Item"_s;
                fgItem.id = u"_blend_fg_%1"_s.arg(m_blendCounter);
                fgItem.properties.insert(u"anchors.fill"_s, u"parent"_s);
                fgItem.properties.insert(u"layer.enabled"_s, true);
                fgItem.properties.insert(u"visible"_s, true);
                fgItem.properties.insert(u"opacity"_s, 0);
                fgItem.children.append(compositedInParent(child));

                // Blend composites bg + fg using the specified mode
                Element blend;
                blend.type = u"GE.Blend"_s;
                blend.properties.insert(u"anchors.fill"_s, u"parent"_s);
                blend.properties.insert(u"source"_s, bgItem.id);
                blend.properties.insert(u"foregroundSource"_s, fgItem.id);
                blend.properties.insert(u"mode"_s, u"\"%1\""_s.arg(mode));

                accumulated.clear();
                accumulated.append(bgItem);
                accumulated.append(fgItem);
                accumulated.append(blend);
            } else {
                // EffectMaker mode: ShaderEffect with custom blend shader

                // Wrap accumulated children as background source
                Element bgItem;
                bgItem.type = u"Item"_s;
                bgItem.id = u"_blend_bg_%1"_s.arg(m_blendCounter);
                bgItem.properties.insert(u"anchors.fill"_s, u"parent"_s);
                bgItem.properties.insert(u"layer.enabled"_s, true);
                bgItem.properties.insert(u"visible"_s, true);
                bgItem.properties.insert(u"opacity"_s, 0);
                bgItem.children = accumulated;

                // Wrap blend-mode child as foreground source
                Element fgItem;
                fgItem.type = u"Item"_s;
                fgItem.id = u"_blend_fg_%1"_s.arg(m_blendCounter);
                fgItem.properties.insert(u"anchors.fill"_s, u"parent"_s);
                fgItem.properties.insert(u"layer.enabled"_s, true);
                fgItem.properties.insert(u"visible"_s, true);
                fgItem.properties.insert(u"opacity"_s, 0);
                fgItem.children.append(compositedInParent(child));

                // Map blend mode string to shader constant
                int blendModeInt = -1; // fallback: normal
                if (mode == "multiply"_L1)         blendModeInt = 0;
                else if (mode == "screen"_L1)      blendModeInt = 1;
                else if (mode == "overlay"_L1)     blendModeInt = 2;
                else if (mode == "darken"_L1)      blendModeInt = 3;
                else if (mode == "lighten"_L1)     blendModeInt = 4;
                else if (mode == "colorDodge"_L1)  blendModeInt = 5;
                else if (mode == "colorBurn"_L1)   blendModeInt = 6;
                else if (mode == "hardLight"_L1)   blendModeInt = 7;
                else if (mode == "softLight"_L1)   blendModeInt = 8;
                else if (mode == "difference"_L1)  blendModeInt = 9;
                else if (mode == "exclusion"_L1)   blendModeInt = 10;
                else if (mode == "linearBurn"_L1)  blendModeInt = 11;
                else if (mode == "linearDodge"_L1) blendModeInt = 12;
                else if (mode == "vividLight"_L1)  blendModeInt = 13;
                else if (mode == "linearLight"_L1) blendModeInt = 14;
                else if (mode == "pinLight"_L1)    blendModeInt = 15;
                else if (mode == "hardMix"_L1)     blendModeInt = 16;
                else if (mode == "subtract"_L1)    blendModeInt = 17;
                else if (mode == "divide"_L1)      blendModeInt = 18;
                else if (mode == "darkerColor"_L1) blendModeInt = 19;
                else if (mode == "lighterColor"_L1) blendModeInt = 20;
                else if (mode == "hue"_L1)         blendModeInt = 21;
                else if (mode == "saturation"_L1)  blendModeInt = 22;
                else if (mode == "color"_L1)       blendModeInt = 23;
                else if (mode == "luminosity"_L1)  blendModeInt = 24;

                // ShaderEffect composites bg + fg using blend mode
                Element shader;
                shader.type = u"ShaderEffect"_s;
                shader.properties.insert(u"anchors.fill"_s, u"parent"_s);
                shader.properties.insert(u"property var source"_s, fgItem.id);
                shader.properties.insert(u"property var background"_s, bgItem.id);
                shader.properties.insert(u"property int blendMode"_s, blendModeInt);
                shader.properties.insert(u"fragmentShader"_s, u"\"blend.frag.qsb\""_s);

                accumulated.clear();
                accumulated.append(bgItem);
                accumulated.append(fgItem);
                accumulated.append(shader);

                m_needsBlendShader = true;
            }

            m_blendCounter++;
        } else {
            accumulated.append(child);
        }
    }

    element->children = accumulated;
}

void QPsdQmlExporterPlugin::applyAdjustmentLayer(const QPsdAbstractLayerItem *item, Element *parent, ImportData * /*imports*/, const QPsdAbstractLayerItem *clipBase) const
{
    const auto *adj = dynamic_cast<const QPsdAdjustmentLayerItem *>(item);
    if (!adj || parent->children.isEmpty())
        return;

    // Qt Quick's software renderer does not run ShaderEffect: NoGPU leaves the
    // layers below unadjusted and reports the adjustment layer.
    if (effectMode() == NoGPU) {
        if (!isIdentityAdjustment(adj))
            reportUnsupported(item, u"adjustment layer %1"_s.arg(adjustmentKindName(adj->adjustmentKey())));
        return;
    }

    const QByteArray key = adj->adjustmentKey();
    const auto ali = item->record().additionalLayerInformation();
    // ALI data may be a QVariantMap (custom plugins) or QPsdDescriptor (v16descriptor plugin)
    QVariantMap data = ali.value(key).toMap();
    if (data.isEmpty() && ali.value(key).canConvert<QPsdDescriptor>()) {
        const auto desc = ali.value(key).value<QPsdDescriptor>();
        const auto hash = desc.data();
        for (auto it = hash.cbegin(); it != hash.cend(); ++it)
            data.insert(QString::fromLatin1(it.key()), it.value());
    }

    if (key == "clrd") {
        applyCameraRawAdjustment(item, data, parent, clipBase);
        return;
    }

    // Wrap all existing children into a source Item
    const QString sourceId = u"_adj_src_%1"_s.arg(m_adjustmentCounter++);
    Element wrapper;
    wrapper.type = "Item";
    wrapper.id = sourceId;
    wrapper.properties.insert("anchors.fill", "parent");
    wrapper.properties.insert("layer.enabled", true);
    wrapper.children = parent->children;
    parent->children.clear();

    // Build ShaderEffect as layer.effect
    Element effect;
    effect.type = "ShaderEffect";
    effect.properties.insert("fragmentShader", u"\"adjustment.frag.qsb\""_s);

    // Helper to set/override a float property
    auto setFloat = [&](const QString &name, qreal value) {
        effect.properties.insert(u"property real %1"_s.arg(name), value);
    };

    // Declare ALL shader uniforms with defaults to avoid "does not have a matching property" warnings
    effect.properties.insert("property int adjustmentType", -1);
    setFloat("brightness", 0);
    setFloat("contrast", 0);
    setFloat("brit_pivot", 0.5);
    setFloat("brit_modern", 0);
    // Levels defaults (identity: shadow=0, highlight=1, midtone=1)
    for (const auto &prefix : {u"lvl"_s, u"lvlR"_s, u"lvlG"_s, u"lvlB"_s}) {
        setFloat(prefix + "_shadowIn"_L1, 0);
        setFloat(prefix + "_highlightIn"_L1, 1);
        setFloat(prefix + "_shadowOut"_L1, 0);
        setFloat(prefix + "_highlightOut"_L1, 1);
        setFloat(prefix + "_midtone"_L1, 1);
    }
    setFloat("exposure", 0); setFloat("offset", 0); setFloat("gamma", 1);
    setFloat("hueShift", 0); setFloat("saturationShift", 0); setFloat("lightnessShift", 0);
    setFloat("bal_shadow_cr", 0); setFloat("bal_shadow_mg", 0); setFloat("bal_shadow_yb", 0);
    setFloat("bal_mid_cr", 0); setFloat("bal_mid_mg", 0); setFloat("bal_mid_yb", 0);
    setFloat("bal_hi_cr", 0); setFloat("bal_hi_mg", 0); setFloat("bal_hi_yb", 0);
    setFloat("bal_preserveLum", 0);
    setFloat("phfl_r", 1); setFloat("phfl_g", 1); setFloat("phfl_b", 1);
    setFloat("phfl_density", 0); setFloat("phfl_preserveLum", 0);
    setFloat("posterizeLevels", 4); setFloat("thresholdLevel", 0.5);
    setFloat("vibrance", 0); setFloat("vibranceSat", 0);
    setFloat("mixr_outR_r", 100); setFloat("mixr_outR_g", 0); setFloat("mixr_outR_b", 0); setFloat("mixr_outR_c", 0);
    setFloat("mixr_outG_r", 0); setFloat("mixr_outG_g", 100); setFloat("mixr_outG_b", 0); setFloat("mixr_outG_c", 0);
    setFloat("mixr_outB_r", 0); setFloat("mixr_outB_g", 0); setFloat("mixr_outB_b", 100); setFloat("mixr_outB_c", 0);
    setFloat("mixr_mono", 0);
    setFloat("bw_red", 40); setFloat("bw_yellow", 60); setFloat("bw_green", 40);
    setFloat("bw_cyan", 60); setFloat("bw_blue", 20); setFloat("bw_magenta", 80);

    // LUT image for curves/gradient map — will be overridden if needed
    QString lutImageId;

    // Override with actual adjustment values
    if (key == "brit") {
        effect.properties.insert("property int adjustmentType", 0);
        // Legacy brightness adds the raw value; modern (non-legacy) parameters
        // live in the CgEd descriptor and apply contrast before brightness
        qreal brightness = data.value(u"brightness"_s).toDouble() / 255.0;
        qreal contrast = data.value(u"contrast"_s).toDouble() / 100.0;
        qreal pivot = 0.5;
        bool modern = false;
        const QVariant cged = ali.value("CgEd");
        if (cged.canConvert<QPsdDescriptor>()) {
            const auto hash = cged.value<QPsdDescriptor>().data();
            if (hash.contains("Brgh") && !hash.value("useLegacy").toBool()) {
                modern = true;
                brightness = hash.value("Brgh").toDouble() / 255.0;
                contrast = hash.value("Cntr").toDouble() / 100.0;
                pivot = hash.value("means", 127.5).toDouble() / 255.0;
            }
        }
        setFloat("brightness", brightness);
        setFloat("contrast", contrast);
        setFloat("brit_pivot", pivot);
        setFloat("brit_modern", modern ? 1.0 : 0.0);
    } else if (key == "levl") {
        effect.properties.insert("property int adjustmentType", 1);
        auto setLevels = [&](const QString &prefix, const QVariantMap &ch) {
            setFloat(prefix + "_shadowIn"_L1, ch.value(u"shadowInput"_s).toDouble() / 255.0);
            setFloat(prefix + "_highlightIn"_L1, ch.value(u"highlightInput"_s).toDouble() / 255.0);
            setFloat(prefix + "_shadowOut"_L1, ch.value(u"shadowOutput"_s).toDouble() / 255.0);
            setFloat(prefix + "_highlightOut"_L1, ch.value(u"highlightOutput"_s).toDouble() / 255.0);
            double mid = ch.value(u"midtoneInput"_s, 100).toDouble();
            setFloat(prefix + "_midtone"_L1, mid / 100.0);
        };
        setLevels("lvl"_L1, data.value(u"rgb"_s).toMap());
        setLevels("lvlR"_L1, data.value(u"red"_s).toMap());
        setLevels("lvlG"_L1, data.value(u"green"_s).toMap());
        setLevels("lvlB"_L1, data.value(u"blue"_s).toMap());
    } else if (key == "curv") {
        effect.properties.insert("property int adjustmentType", 2);
        QImage lut(256, 1, QImage::Format_RGBA8888);
        const auto rgbCurve = QtPsdGui::curveLut(data.value(u"rgb"_s).toList());
        const auto redCurve = QtPsdGui::curveLut(data.value(u"red"_s).toList());
        const auto greenCurve = QtPsdGui::curveLut(data.value(u"green"_s).toList());
        const auto blueCurve = QtPsdGui::curveLut(data.value(u"blue"_s).toList());
        // Compose the master (rgb) curve into each channel curve. The alpha
        // channel must stay opaque: Qt uploads textures premultiplied, so any
        // data stored in alpha would corrupt the RGB texels
        for (int i = 0; i < 256; i++) {
            auto *pixel = reinterpret_cast<quint8 *>(lut.scanLine(0)) + i * 4;
            pixel[0] = redCurve[rgbCurve[i]];
            pixel[1] = greenCurve[rgbCurve[i]];
            pixel[2] = blueCurve[rgbCurve[i]];
            pixel[3] = 255;
        }
        const QString lutName = imageStore.save(imageFileName(item->name() + "_lut"_L1, "PNG"_L1), lut, "PNG");
        lutImageId = u"_adj_lut_%1"_s.arg(m_adjustmentCounter - 1);
        Element lutItem;
        lutItem.type = "Image";
        lutItem.id = lutImageId;
        lutItem.properties.insert("source", u"\"images/%1\""_s.arg(lutName));
        lutItem.properties.insert("visible", false);
        parent->children.append(lutItem);
    } else if (key == "expA") {
        effect.properties.insert("property int adjustmentType", 3);
        setFloat("exposure", data.value(u"exposure"_s).toDouble());
        setFloat("offset", data.value(u"offset"_s).toDouble());
        setFloat("gamma", data.value(u"gamma"_s, 1.0).toDouble());
    } else if (key == "hue2") {
        effect.properties.insert("property int adjustmentType", 4);
        auto master = data.value(u"master"_s).toMap();
        setFloat("hueShift", master.value(u"hue"_s).toDouble());
        setFloat("saturationShift", master.value(u"saturation"_s).toDouble());
        setFloat("lightnessShift", master.value(u"lightness"_s).toDouble());
    } else if (key == "blnc") {
        effect.properties.insert("property int adjustmentType", 5);
        auto shadows = data.value(u"shadows"_s).toMap();
        auto midtones = data.value(u"midtones"_s).toMap();
        auto highlights = data.value(u"highlights"_s).toMap();
        setFloat("bal_shadow_cr", shadows.value(u"cyanRed"_s).toDouble());
        setFloat("bal_shadow_mg", shadows.value(u"magentaGreen"_s).toDouble());
        setFloat("bal_shadow_yb", shadows.value(u"yellowBlue"_s).toDouble());
        setFloat("bal_mid_cr", midtones.value(u"cyanRed"_s).toDouble());
        setFloat("bal_mid_mg", midtones.value(u"magentaGreen"_s).toDouble());
        setFloat("bal_mid_yb", midtones.value(u"yellowBlue"_s).toDouble());
        setFloat("bal_hi_cr", highlights.value(u"cyanRed"_s).toDouble());
        setFloat("bal_hi_mg", highlights.value(u"magentaGreen"_s).toDouble());
        setFloat("bal_hi_yb", highlights.value(u"yellowBlue"_s).toDouble());
        setFloat("bal_preserveLum", data.value(u"preserveLuminosity"_s).toBool() ? 1.0 : 0.0);
    } else if (key == "phfl") {
        effect.properties.insert("property int adjustmentType", 6);
        QColor c = data.value(u"color"_s).value<QColor>();
        if (!c.isValid()) c = QColor(255, 147, 0);
        setFloat("phfl_r", c.redF());
        setFloat("phfl_g", c.greenF());
        setFloat("phfl_b", c.blueF());
        setFloat("phfl_density", data.value(u"density"_s).toDouble() / 100.0);
        setFloat("phfl_preserveLum", data.value(u"preserveLuminosity"_s).toBool() ? 1.0 : 0.0);
    } else if (key == "nvrt") {
        effect.properties.insert("property int adjustmentType", 7);
    } else if (key == "post") {
        effect.properties.insert("property int adjustmentType", 8);
        // "post" is a raw u16 (level count), not a descriptor map
        const int postLevels = ali.value(key).toInt();
        setFloat("posterizeLevels", postLevels > 1 ? postLevels : 4.0);
    } else if (key == "thrs") {
        effect.properties.insert("property int adjustmentType", 9);
        // "thrs" is a raw u16 (threshold level 1-255), not a descriptor map
        const int thresholdLevel = ali.value(key).toInt();
        setFloat("thresholdLevel", (thresholdLevel > 0 ? thresholdLevel : 128) / 255.0);
    } else if (key == "mixr") {
        effect.properties.insert("property int adjustmentType", 11);
        auto mono = data.value(u"monochrome"_s).toBool();
        setFloat("mixr_mono", mono ? 1.0 : 0.0);
        auto red = data.value(u"red"_s).toMap();
        auto green = data.value(u"green"_s).toMap();
        auto blue = data.value(u"blue"_s).toMap();
        auto src = mono ? data.value(u"gray"_s).toMap() : red;
        setFloat("mixr_outR_r", src.value(u"red"_s).toDouble());
        setFloat("mixr_outR_g", src.value(u"green"_s).toDouble());
        setFloat("mixr_outR_b", src.value(u"blue"_s).toDouble());
        setFloat("mixr_outR_c", src.value(u"constant"_s).toDouble());
        if (!mono) {
            setFloat("mixr_outG_r", green.value(u"red"_s).toDouble());
            setFloat("mixr_outG_g", green.value(u"green"_s).toDouble());
            setFloat("mixr_outG_b", green.value(u"blue"_s).toDouble());
            setFloat("mixr_outG_c", green.value(u"constant"_s).toDouble());
            setFloat("mixr_outB_r", blue.value(u"red"_s).toDouble());
            setFloat("mixr_outB_g", blue.value(u"green"_s).toDouble());
            setFloat("mixr_outB_b", blue.value(u"blue"_s).toDouble());
            setFloat("mixr_outB_c", blue.value(u"constant"_s).toDouble());
        }
    } else if (key == "grdm") {
        effect.properties.insert("property int adjustmentType", 13);
        QImage lut(256, 1, QImage::Format_RGBA8888);
        const QList<QRgb> table = QtPsdGui::gradientMapLut(data);
        for (int i = 0; i < 256; i++) {
            auto *pixel = reinterpret_cast<quint8 *>(lut.scanLine(0)) + i * 4;
            pixel[0] = qRed(table[i]);
            pixel[1] = qGreen(table[i]);
            pixel[2] = qBlue(table[i]);
            pixel[3] = 255;
        }
        const QString lutName = imageStore.save(imageFileName(item->name() + "_lut"_L1, "PNG"_L1), lut, "PNG");
        lutImageId = u"_adj_lut_%1"_s.arg(m_adjustmentCounter - 1);
        Element lutItem;
        lutItem.type = "Image";
        lutItem.id = lutImageId;
        lutItem.properties.insert("source", u"\"images/%1\""_s.arg(lutName));
        lutItem.properties.insert("visible", false);
        parent->children.append(lutItem);
    } else if (key == "blwh") {
        effect.properties.insert("property int adjustmentType", 12);
        // Descriptor keys use 4-char codes: "Rd  ", "Yllw", "Grn ", "Cyn ", "Bl  ", "Mgnt"
        setFloat("bw_red", data.value(u"Rd  "_s).toDouble());
        setFloat("bw_yellow", data.value(u"Yllw"_s).toDouble());
        setFloat("bw_green", data.value(u"Grn "_s).toDouble());
        setFloat("bw_cyan", data.value(u"Cyn "_s).toDouble());
        setFloat("bw_blue", data.value(u"Bl  "_s).toDouble());
        setFloat("bw_magenta", data.value(u"Mgnt"_s).toDouble());
    } else if (key == "vibA") {
        effect.properties.insert("property int adjustmentType", 10);
        setFloat("vibrance", data.value(u"vibrance"_s).toDouble() / 100.0);
        setFloat("vibranceSat", data.value(u"Strt"_s).toDouble() / 100.0);
    } else {
        // Unknown adjustment type: no shader for it, left out and reported
        // unless leaving it out changes nothing
        if (!isIdentityAdjustment(adj))
            reportUnsupported(item, u"adjustment layer %1"_s.arg(adjustmentKindName(key)));
        parent->children = wrapper.children;
        return;
    }

    // Bind curvesLUT to the LUT image if one was created. The sampler is
    // declared unconditionally in adjustment.frag, and since Qt 6.5 a
    // declared sampler without a matching property renders black — bind a
    // dummy source when this adjustment doesn't use a LUT.
    if (!lutImageId.isEmpty())
        effect.properties.insert("property var curvesLUT", lutImageId);
    else
        effect.properties.insert("property var curvesLUT",
                                 u"ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }"_s);

    // Weight the adjustment by its raster mask and clipping-base coverage
    // (plus the layer opacity) instead of applying it to the whole canvas
    setFloat("adjWeight", adj->opacity());
    const QImage weight = QtPsdGui::adjustmentWeightMask(adj, clipBase, canvasSize());
    QString weightImageId;
    if (!weight.isNull()) {
        const QString weightName = imageStore.save(imageFileName(item->name() + "_weight"_L1, "PNG"_L1), weight, "PNG");
        if (!weightName.isEmpty()) {
            weightImageId = u"_adj_weight_%1"_s.arg(m_adjustmentCounter - 1);
            Element weightItem;
            weightItem.type = "Image";
            weightItem.id = weightImageId;
            weightItem.properties.insert("source", u"\"images/%1\""_s.arg(weightName));
            weightItem.properties.insert("visible", false);
            parent->children.append(weightItem);
        }
    }
    if (!weightImageId.isEmpty()) {
        effect.properties.insert("property var weightMask", weightImageId);
        setFloat("useWeightMask", 1.0);
    } else {
        effect.properties.insert("property var weightMask",
                                 u"ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }"_s);
        setFloat("useWeightMask", 0.0);
    }

    wrapper.layers.append(effect);
    parent->children.append(wrapper);
    m_needsAdjustmentShader = true;
}

// Camera Raw filter (clrd): Clarity, then Dehaze, ported from QPsdView
// (QtPsdGui applyClarity / applyDehaze in src/psdgui/qpsdadjustments.cpp, fitted
// against the Photoshop composites of psd-zoo adjustment/clarity_* and
// dehaze_*). Neighbourhood filters cannot be a single per-pixel shader, so the
// layers below are rendered into a texture and run through a chain of
// ShaderEffect passes of cameraraw.frag.qsb, each rendered into a float
// ShaderEffectSource at canvas resolution:
//   clarity > 0: down (luma box mean to <= 64 px), blurh/blurv (Gaussian with
//     sigma = the larger canvas side), clarity (midtone local contrast)
//   dehaze != 0: dark (dark channel), reduceN (atmospheric light A: the mean
//     colour of the texels with the brightest dark channel, 8x8 blocks down
//     to one texel)
//   dehaze > 0: rimh/rimv (Gaussian sigma 13.5 of luma), rim (darken-only
//     local contrast), trans (raw transmission), boxh/boxv + coef +
//     coefh/coefv (guided filter, radius 20, eps 0.0007)
//   final: the dehazed colour (or haze added for dehaze < 0), mixed with the
//     layers below by the layer opacity and the weight mask.
// The software scene graph ignores ShaderEffect; there the layers below stay
// visible (GraphicsInfo.api) and the adjustment is simply not applied.
void QPsdQmlExporterPlugin::applyCameraRawAdjustment(const QPsdAbstractLayerItem *item, const QVariantMap &data, Element *parent, const QPsdAbstractLayerItem *clipBase) const
{
    const auto *adj = dynamic_cast<const QPsdAdjustmentLayerItem *>(item);
    if (!adj || parent->children.isEmpty())
        return;

    const qreal clarity = qBound(-100.0, data.value(u"clarity"_s).toDouble(), 100.0);
    const qreal dehaze = qBound(-100.0, data.value(u"dehaze"_s).toDouble(), 100.0);
    // Negative clarity has no fitted model (QPsdView leaves it out too: on
    // clarity_negative Photoshop's change is within about one level)
    if (clarity < 0.0)
        reportUnsupported(item, u"Camera Raw negative clarity"_s);
    // The psd-zoo descriptors hold only these two; other Camera Raw settings
    // have no shader pass here
    for (auto it = data.cbegin(); it != data.cend(); ++it) {
        if (it.key() != "clarity"_L1 && it.key() != "dehaze"_L1)
            reportUnsupported(item, u"Camera Raw %1"_s.arg(it.key()));
    }
    const bool doClarity = clarity > 0.0;
    if (!doClarity && dehaze == 0.0)
        return;

    const int n = m_adjustmentCounter++;
    const int w = qMax(1, canvasSize().width());
    const int h = qMax(1, canvasSize().height());
    const auto textureSize = [](int tw, int th) { return u"Qt.size(%1, %2)"_s.arg(tw).arg(th); };
    const QString none = u"ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }"_s;
    // Standard deviation of the three box passes QPsdView blurs with (box
    // radius round((sqrt(4 sigma^2 + 1) - 1) / 2))
    const auto threeBoxSigma = [](qreal sigma) {
        const int r = qMax(1, qRound((std::sqrt(4.0 * sigma * sigma + 1.0) - 1.0) / 2.0));
        return std::sqrt(((2.0 * r + 1.0) * (2.0 * r + 1.0) - 1.0) / 4.0);
    };

    // The layers below, rendered at canvas resolution
    Element content;
    content.type = "Item";
    content.id = u"_adj_src_%1"_s.arg(n);
    content.properties.insert("anchors.fill", "parent");
    content.children = parent->children;
    parent->children.clear();
    parent->children.append(content);

    const QString sourceTexture = u"_cr_%1_src"_s.arg(n);
    {
        Element source;
        source.type = "ShaderEffectSource";
        source.id = sourceTexture;
        source.properties.insert("anchors.fill", "parent");
        source.properties.insert("sourceItem", content.id);
        source.properties.insert("hideSource", u"GraphicsInfo.api !== GraphicsInfo.Software"_s);
        source.properties.insert("visible", false);
        source.properties.insert("textureSize", textureSize(w, h));
        parent->children.append(source);
    }

    // A ShaderEffect running cameraraw.frag.qsb; every uniform and sampler is
    // declared (a declared sampler without a property renders black)
    const auto makeEffect = [&](const QString &id, int pass, const QVariantHash &values) {
        Element effect;
        effect.type = "ShaderEffect";
        effect.id = id;
        effect.properties.insert("anchors.fill", "parent");
        effect.properties.insert("fragmentShader", u"\"cameraraw.frag.qsb\""_s);
        effect.properties.insert("property int crPass", pass);
        for (const auto *name : { "imgPremul", "lumaIn", "dirX", "dirY", "sigma", "radius", "lowW", "lowH",
                                  "strength", "expo", "eps", "finalMode", "useWeightMask" }) {
            effect.properties.insert(u"property real %1"_s.arg(QLatin1String(name)), 0.0);
        }
        for (const auto *name : { "inW", "outW" })
            effect.properties.insert(u"property real %1"_s.arg(QLatin1String(name)), qreal(w));
        for (const auto *name : { "inH", "outH" })
            effect.properties.insert(u"property real %1"_s.arg(QLatin1String(name)), qreal(h));
        effect.properties.insert("property real cell", 1.0);
        effect.properties.insert("property real adjWeight", 1.0);
        for (const auto *name : { "source", "image", "aux", "light", "weightMask" })
            effect.properties.insert(u"property var %1"_s.arg(QLatin1String(name)), none);
        for (auto it = values.cbegin(); it != values.cend(); ++it) {
            const bool sampler = it.value().typeId() == QMetaType::QString;
            effect.properties.insert(u"property %1 %2"_s.arg(sampler ? "var"_L1 : "real"_L1, it.key()), it.value());
        }
        return effect;
    };
    // An intermediate pass, rendered into a float texture of outW x outH
    // texels; returns the texture's id
    const auto addPass = [&](const QString &name, int pass, int outW, int outH, QVariantHash values) {
        values.insert(u"outW"_s, qreal(outW));
        values.insert(u"outH"_s, qreal(outH));
        Element effect = makeEffect(u"_cr_%1_%2"_s.arg(n).arg(name), pass, values);
        effect.properties.insert("blending", false);
        Element texture;
        texture.type = "ShaderEffectSource";
        texture.id = effect.id + "_tex"_L1;
        texture.properties.insert("anchors.fill", "parent");
        texture.properties.insert("sourceItem", effect.id);
        texture.properties.insert("hideSource", true);
        texture.properties.insert("visible", false);
        texture.properties.insert("format", u"ShaderEffectSource.RGBA32F"_s);
        texture.properties.insert("textureSize", textureSize(outW, outH));
        parent->children.append(effect);
        parent->children.append(texture);
        return texture.id;
    };
    // Pass numbers of cameraraw.frag
    enum { DownLuma, Blur, Clarity, Dark, Reduce, Rim, Trans, Box, Coef, Final };

    // Clarity: Y' = Y + 0.8 * amount / 100 * (Y - G(Y)) * w(Y), G a Gaussian
    // with sigma = the larger canvas side, computed on a luma grid of at most
    // 64 texels a side (the blur is far wider than a grid cell)
    QString image = sourceTexture;
    qreal imagePremultiplied = 1.0;
    if (doClarity) {
        const int cell = qBound(1, int(std::ceil(qMax(w, h) / 64.0)), 64);
        const int lowW = (w + cell - 1) / cell;
        const int lowH = (h + cell - 1) / cell;
        const qreal sigma = threeBoxSigma(qMax(w, h)) / cell;
        const qreal radius = qMin(255.0, std::ceil(4.0 * sigma));
        const QString down = addPass(u"down"_s, DownLuma, lowW, lowH,
            { { u"image"_s, sourceTexture }, { u"imgPremul"_s, 1.0 }, { u"cell"_s, qreal(cell) } });
        const QString blurH = addPass(u"blurh"_s, Blur, lowW, lowH,
            { { u"image"_s, down }, { u"inW"_s, qreal(lowW) }, { u"inH"_s, qreal(lowH) },
              { u"dirX"_s, 1.0 }, { u"sigma"_s, sigma }, { u"radius"_s, radius } });
        const QString blurV = addPass(u"blurv"_s, Blur, lowW, lowH,
            { { u"image"_s, blurH }, { u"inW"_s, qreal(lowW) }, { u"inH"_s, qreal(lowH) },
              { u"dirY"_s, 1.0 }, { u"sigma"_s, sigma }, { u"radius"_s, radius } });
        image = addPass(u"clarity"_s, Clarity, w, h,
            { { u"image"_s, sourceTexture }, { u"imgPremul"_s, 1.0 }, { u"aux"_s, blurV },
              { u"cell"_s, qreal(cell) }, { u"lowW"_s, qreal(lowW) }, { u"lowH"_s, qreal(lowH) },
              { u"strength"_s, 0.8 * clarity / 100.0 } });
        imagePremultiplied = 0.0;
    }

    // clarity and dehaze are not uniforms; they document the Camera Raw amounts
    QVariantHash finalValues { { u"source"_s, sourceTexture }, { u"image"_s, image },
                               { u"imgPremul"_s, imagePremultiplied },
                               { u"clarity"_s, clarity }, { u"dehaze"_s, dehaze } };
    if (dehaze != 0.0) {
        // Atmospheric light from the dark channel of the clarity result
        QString light = addPass(u"dark"_s, Dark, w, h,
            { { u"image"_s, image }, { u"imgPremul"_s, imagePremultiplied } });
        constexpr int ReduceBlock = 8;
        int inW = w;
        int inH = h;
        for (int step = 0; inW > 1 || inH > 1; ++step) {
            const int outW = (inW + ReduceBlock - 1) / ReduceBlock;
            const int outH = (inH + ReduceBlock - 1) / ReduceBlock;
            light = addPass(u"reduce%1"_s.arg(step), Reduce, outW, outH,
                { { u"image"_s, light }, { u"inW"_s, qreal(inW) }, { u"inH"_s, qreal(inH) },
                  { u"cell"_s, qreal(ReduceBlock) } });
            inW = outW;
            inH = outH;
        }
        finalValues.insert(u"light"_s, light);

        const qreal a = dehaze / 100.0;
        if (dehaze > 0.0) {
            // Darken-only rim step, then dark channel prior haze removal with a
            // guided-filter refined transmission
            const qreal rimSigma = threeBoxSigma(13.0);
            const qreal rimRadius = std::ceil(4.0 * rimSigma);
            const QString rimH = addPass(u"rimh"_s, Blur, w, h,
                { { u"image"_s, image }, { u"imgPremul"_s, imagePremultiplied }, { u"lumaIn"_s, 1.0 },
                  { u"dirX"_s, 1.0 }, { u"sigma"_s, rimSigma }, { u"radius"_s, rimRadius } });
            const QString rimV = addPass(u"rimv"_s, Blur, w, h,
                { { u"image"_s, rimH }, { u"dirY"_s, 1.0 }, { u"sigma"_s, rimSigma }, { u"radius"_s, rimRadius } });
            const QString rim = addPass(u"rim"_s, Rim, w, h,
                { { u"image"_s, image }, { u"imgPremul"_s, imagePremultiplied }, { u"aux"_s, rimV },
                  { u"strength"_s, 1.4 * a * a } });
            const QString trans = addPass(u"trans"_s, Trans, w, h,
                { { u"image"_s, rim }, { u"light"_s, light },
                  { u"strength"_s, qMin(0.97, std::sqrt(a)) }, { u"expo"_s, 1.4 * (1.0 - a) } });
            constexpr qreal GuidedRadius = 20.0;
            const QString boxH = addPass(u"boxh"_s, Box, w, h,
                { { u"image"_s, trans }, { u"dirX"_s, 1.0 }, { u"radius"_s, GuidedRadius } });
            const QString boxV = addPass(u"boxv"_s, Box, w, h,
                { { u"image"_s, boxH }, { u"dirY"_s, 1.0 }, { u"radius"_s, GuidedRadius } });
            const QString coef = addPass(u"coef"_s, Coef, w, h,
                { { u"image"_s, boxV }, { u"eps"_s, 0.0007 } });
            const QString coefH = addPass(u"coefh"_s, Box, w, h,
                { { u"image"_s, coef }, { u"dirX"_s, 1.0 }, { u"radius"_s, GuidedRadius } });
            const QString coefV = addPass(u"coefv"_s, Box, w, h,
                { { u"image"_s, coefH }, { u"dirY"_s, 1.0 }, { u"radius"_s, GuidedRadius } });
            finalValues.insert(u"image"_s, rim);
            finalValues.insert(u"imgPremul"_s, 0.0);
            finalValues.insert(u"aux"_s, coefV);
            finalValues.insert(u"finalMode"_s, 1.0);
        } else {
            // Haze added towards A, less on saturated colours
            finalValues.insert(u"strength"_s, 1.08 * -a);
            finalValues.insert(u"finalMode"_s, 2.0);
        }
    }

    // Weight the result by the raster mask and clipping-base coverage (plus
    // the layer opacity), as the other adjustments
    finalValues.insert(u"adjWeight"_s, adj->opacity());
    const QImage weight = QtPsdGui::adjustmentWeightMask(adj, clipBase, canvasSize());
    if (!weight.isNull()) {
        const QString weightName = imageStore.save(imageFileName(item->name() + "_weight"_L1, "PNG"_L1), weight, "PNG");
        if (!weightName.isEmpty()) {
            Element weightItem;
            weightItem.type = "Image";
            weightItem.id = u"_adj_weight_%1"_s.arg(n);
            weightItem.properties.insert("source", u"\"images/%1\""_s.arg(weightName));
            weightItem.properties.insert("visible", false);
            parent->children.append(weightItem);
            finalValues.insert(u"weightMask"_s, weightItem.id);
            finalValues.insert(u"useWeightMask"_s, 1.0);
        }
    }

    Element result = makeEffect(u"_cr_%1_final"_s.arg(n), Final, finalValues);
    result.properties.insert("visible", u"GraphicsInfo.api !== GraphicsInfo.Software"_s);
    parent->children.append(result);
    m_needsCameraRawShader = true;
}

namespace {
// The ChFX (satin) descriptor of the layer's lmfx / lfx2 effects, empty
// without one. QPsdAbstractLayerItem::satin() decodes what QPsdView draws;
// the contour is only in the descriptor.
QHash<QByteArray, QVariant> satinDescriptor(const QPsdAbstractLayerItem *item)
{
    const auto ali = item->record().additionalLayerInformation();
    for (const char *key : { "lmfx", "lfx2" }) {
        if (!ali.contains(key) || !ali.value(key).canConvert<QPsdDescriptor>())
            continue;
        const auto fx = ali.value(key).value<QPsdDescriptor>().data();
        const QVariant chfx = fx.value("ChFX");
        if (chfx.canConvert<QPsdDescriptor>())
            return chfx.value<QPsdDescriptor>().data();
        return {};
    }
    return {};
}

// True when the effect's contour maps the field to itself: Photoshop's
// "Linear" contour, the curve (0, 0) - (255, 255). No contour is linear too.
// (key MpgS for satin, TrnS for the shadows)
bool contourIsLinear(const QHash<QByteArray, QVariant> &effect, const QByteArray &key)
{
    const QVariant mpgs = effect.value(key);
    if (!mpgs.canConvert<QPsdDescriptor>())
        return true;
    const auto curve = mpgs.value<QPsdDescriptor>().data().value("Crv ").toList();
    if (curve.isEmpty())
        return true;
    for (const QVariant &point : curve) {
        if (!point.canConvert<QPsdDescriptor>())
            return false;
        const auto p = point.value<QPsdDescriptor>().data();
        if (!qFuzzyCompare(1.0 + p.value("Hrzn").toDouble(), 1.0 + p.value("Vrtc").toDouble()))
            return false;
    }
    return true;
}

// The blend mode numbering of satin.frag (the one of blend.frag), -1 = Normal
int satinShaderBlendMode(QPsdBlend::Mode mode)
{
    using M = QPsdBlend::Mode;
    switch (mode) {
    case M::Multiply:     return 0;
    case M::Screen:       return 1;
    case M::Overlay:      return 2;
    case M::Darken:       return 3;
    case M::Lighten:      return 4;
    case M::ColorDodge:   return 5;
    case M::ColorBurn:    return 6;
    case M::HardLight:    return 7;
    case M::SoftLight:    return 8;
    case M::Difference:   return 9;
    case M::Exclusion:    return 10;
    case M::LinearBurn:   return 11;
    case M::LinearDodge:  return 12;
    case M::VividLight:   return 13;
    case M::LinearLight:  return 14;
    case M::PinLight:     return 15;
    case M::HardMix:      return 16;
    case M::Subtract:     return 17;
    case M::Divide:       return 18;
    case M::DarkerColor:  return 19;
    case M::LighterColor: return 20;
    case M::Hue:          return 21;
    case M::Saturation:   return 22;
    case M::Color:        return 23;
    case M::Luminosity:   return 24;
    default:              return -1;
    }
}
} // namespace

// Satin is drawn on the layers whose item carries its own layer.effect chain
// (image and shape layers) whenever the effect mode can run shaders. Text
// and group layers keep reporting it (reportUnsupportedEffects()).
bool QPsdQmlExporterPlugin::drawsSatin(const QPsdAbstractLayerItem *item) const
{
    if (!item || effectMode() == NoGPU || item->satin().isEmpty())
        return false;
    // The image a Native Button's export hint names keeps its effects
    // baked (saveLayerImage()); drawing the satin again would double it
    if (isMergedSourceLayer(item))
        return false;
    return item->type() == QPsdAbstractLayerItem::Image
        || item->type() == QPsdAbstractLayerItem::Shape;
}

// Satin (ChFX) as QPsdView draws it (QtPsdGui::satinField / applyInnerEffects
// in src/psdgui/qpsdeffectraster.cpp): the layer alpha shifted by +/- the
// light offset (cos a * d, -sin a * d, rounded to whole pixels), differenced,
// blurred twice by a box of radius round(size / 2) (horizontal then
// vertical), optionally inverted, coloured, clipped to the layer alpha and
// blended over the layer with the effect's blend mode and opacity. The
// element is a layer.effect: an Item whose 'source' is the layer texture,
// holding four ShaderEffect passes of satin.frag.qsb; the first three render
// into float ShaderEffectSource textures, the last one is the visible
// result. Nothing is baked. The contour and a Dissolve blend mode are not
// drawn and are reported.
QPsdQmlExporterPlugin::Element QPsdQmlExporterPlugin::satinEffect(const QPsdAbstractLayerItem *item) const
{
    const QCborMap satin = item->satin();
    const QString root = u"_satin_%1"_s.arg(m_satinCounter++);

    // The descriptor values come from the file: clamp them to Photoshop's
    // ranges (distance 1-250 px, size 0-250 px, opacity 0-100 %)
    const auto bounded = [](qreal v, qreal lo, qreal hi, qreal fallback) {
        return qIsFinite(v) ? qBound(lo, v, hi) : fallback;
    };
    const qreal angle = bounded(satin.value("angle"_L1).toDouble(), -360.0, 360.0, 19.0);
    const qreal distance = bounded(satin.value("distance"_L1).toDouble(), 0.0, 250.0, 11.0);
    const qreal size = bounded(satin.value("size"_L1).toDouble(), 0.0, 250.0, 14.0);
    const qreal opacity = bounded(satin.value("opacity"_L1).toDouble(1.0), 0.0, 1.0, 1.0);
    const bool invert = satin.value("invert"_L1).toBool();
    QColor color(satin.value("color"_L1).toString());
    if (!color.isValid())
        color = Qt::black;
    const QPsdBlend::Mode mode = QPsdBlend::from(satin.value("mode"_L1).toString().toLatin1());

    const qreal rad = qDegreesToRadians(angle);
    const int dx = qRound(qCos(rad) * distance);
    const int dy = -qRound(qSin(rad) * distance);
    const int radius = qMax(1, qRound(size / 2.0));

    if (mode == QPsdBlend::Mode::Dissolve)
        reportUnsupported(item, u"satin blend mode Dissolve"_s);
    if (!contourIsLinear(satinDescriptor(item), "MpgS"))
        reportUnsupported(item, u"satin contour"_s);

    Element effect;
    effect.type = "Item";
    effect.id = root;
    effect.properties.insert("property var source", u"null"_s);
    // Not uniforms: the decoded satin parameters, for readers of the QML
    effect.properties.insert("property real satinAngle", angle);
    effect.properties.insert("property real satinDistance", distance);
    effect.properties.insert("property real satinSize", size);

    const QString none = u"ShaderEffectSource { sourceItem: Rectangle { width: 1; height: 1 } }"_s;
    // Offsets of one layer pixel in texture coordinates (the effect item has
    // the size of the layer item)
    const QString unitX = u"%1 / width"_s.arg(horizontalScale);
    const QString unitY = u"%1 / height"_s.arg(verticalScale);
    QString field = none;
    for (int pass = 0; pass < 4; ++pass) {
        const bool horizontal = pass % 2 == 0;
        Element shader;
        shader.type = "ShaderEffect";
        shader.id = u"%1_p%2"_s.arg(root).arg(pass);
        shader.properties.insert("anchors.fill", "parent");
        shader.properties.insert("fragmentShader", u"\"satin.frag.qsb\""_s);
        shader.properties.insert("property var source", u"%1.source"_s.arg(root));
        shader.properties.insert("property var field", field);
        shader.properties.insert("property int satinPass", pass);
        shader.properties.insert("property int blendMode", satinShaderBlendMode(mode));
        shader.properties.insert("property int radius", radius);
        shader.properties.insert("property real invert", invert ? 1.0 : 0.0);
        shader.properties.insert("property real satinOpacity", opacity);
        shader.properties.insert("property vector2d offset",
                                 u"Qt.vector2d(%1 * %2, %3 * %4)"_s.arg(dx).arg(unitX).arg(dy).arg(unitY));
        shader.properties.insert("property vector2d dir", horizontal
                                     ? u"Qt.vector2d(%1, 0)"_s.arg(unitX)
                                     : u"Qt.vector2d(0, %1)"_s.arg(unitY));
        shader.properties.insert("property color satinColor", u"\"%1\""_s.arg(color.name(QColor::HexRgb)));
        if (pass < 3) {
            shader.properties.insert("blending", false);
            Element texture;
            texture.type = "ShaderEffectSource";
            texture.id = shader.id + "_tex"_L1;
            texture.properties.insert("anchors.fill", "parent");
            texture.properties.insert("sourceItem", shader.id);
            texture.properties.insert("hideSource", true);
            texture.properties.insert("visible", false);
            texture.properties.insert("format", u"ShaderEffectSource.RGBA16F"_s);
            effect.children.append(shader);
            effect.children.append(texture);
            field = texture.id;
        } else {
            effect.children.append(shader);
        }
    }
    m_needsSatinShader = true;
    return effect;
}

namespace {
// All Caps / Small Caps of a run. Photoshop draws All Caps with the font's
// 'cpsp' feature and Small Caps with 'smcp' when the font has it; Qt's
// synthesised small caps stay the fallback for fonts without 'smcp'.
void insertCaps(QVariantHash &properties, const QFont &font, int fontCaps, const QString &text)
{
    if (fontCaps == 1) {
        if (QtPsdGui::fontFeatureSubstitutesGlyphs(font, text, "smcp"))
            properties.insert("font.features", "({ \"smcp\": 1 })"_L1);
        else
            properties.insert("font.capitalization", "Font.SmallCaps"_L1);
    } else if (fontCaps == 2) {
        properties.insert("font.capitalization", "Font.AllUppercase"_L1);
        properties.insert("font.features", "({ \"cpsp\": 1 })"_L1);
    }
}
}

namespace {
// Photoshop's faux italic slants the regular glyphs about the baseline by
// about 14 degrees (measured against Photoshop-merged composites)
constexpr qreal fauxItalicShear = 0.25;
// Photoshop's faux bold strokes the glyphs and widens every advance by
// about 2.5% of the font size
constexpr qreal fauxBoldAdvance = 0.025;
// Photoshop's stroke is thinner than the 1 px Text.Outline: the outline is
// drawn at this fraction of the text color's alpha (scored against the
// Photoshop-merged composites of text/faux_bold.psd and text/bold.psd)
constexpr qreal fauxBoldOutlineOpacity = 0.19;

// Tracking (1/1000 em) of each run of the layer, read from its EngineData.
// QPsdTextLayerItem keeps the tracking in the run's font only when
// ligatures are off. Empty when the layer has no EngineData (e.g. Figma
// imports) or it cannot be read.
QList<qreal> runTrackings(const QPsdTextLayerItem *text)
{
    const auto tysh = text->record().additionalLayerInformation().value("TySh").value<QPsdTypeToolObjectSetting>();
    const auto engineDataData = tysh.textData().data().value("EngineData").toByteArray();
    if (engineDataData.isEmpty())
        return {};
    QPsdEngineDataParser::ParseError parseError;
    const auto engineData = QPsdEngineDataParser::parseEngineData(engineDataData, &parseError);
    if (parseError)
        return {};
    const auto styleSheetSet = engineData.value("DocumentResources"_L1).toMap().value("StyleSheetSet"_L1).toArray();
    const qreal baseTracking = styleSheetSet.isEmpty()
        ? 0
        : styleSheetSet.first().toMap().value("StyleSheetData"_L1).toMap().value("Tracking"_L1).toDouble();
    const auto styleRun = engineData.value("EngineDict"_L1).toMap().value("StyleRun"_L1).toMap();
    const auto runArray = styleRun.value("RunArray"_L1).toArray();
    const auto runLengthArray = styleRun.value("RunLengthArray"_L1).toArray();

    // Style runs as (end position, tracking)
    QList<std::pair<qint64, qreal>> styleRuns;
    qint64 end = 0;
    const qsizetype count = std::min(runArray.size(), runLengthArray.size());
    for (qsizetype i = 0; i < count; ++i) {
        end += std::max<qint64>(0, runLengthArray.at(i).toInteger());
        const auto data = runArray.at(i).toMap().value("StyleSheet"_L1).toMap().value("StyleSheetData"_L1).toMap();
        const qreal tracking = data.contains("Tracking"_L1) ? data.value("Tracking"_L1).toDouble() : baseTracking;
        styleRuns.append({ end, std::isfinite(tracking) ? tracking : 0 });
    }

    // The runs of the item cover the text in order: take the tracking of
    // the style run each of them starts in
    QList<qreal> ret;
    qint64 position = 0;
    for (const auto &run : text->runs()) {
        qreal tracking = 0;
        for (const auto &[styleEnd, styleTracking] : std::as_const(styleRuns)) {
            if (position < styleEnd) {
                tracking = styleTracking;
                break;
            }
        }
        ret.append(tracking);
        position += run.text.size();
    }
    return ret;
}

// True when the text has no type tool data (TySh) of its own, as text built
// by an importer (Figma); its geometry is then QPsdTextLayerItem::transform()
bool hasTypeToolTransform(const QPsdTextLayerItem *text)
{
    const auto tysh = text->record().additionalLayerInformation().value("TySh").value<QPsdTypeToolObjectSetting>();
    return tysh.transform().size() >= 6;
}

// Transform of the text (type tool) to the document, without translation.
// Text without TySh data (Figma) takes the linear part of transform().
QTransform textTransform(const QPsdTextLayerItem *text)
{
    const auto tysh = text->record().additionalLayerInformation().value("TySh").value<QPsdTypeToolObjectSetting>();
    const auto t = tysh.transform();
    if (t.size() < 6) {
        const QTransform m = text->transform();
        return QTransform(m.m11(), m.m12(), m.m21(), m.m22(), 0, 0);
    }
    return QTransform(t[0], t[1], t[2], t[3], 0, 0);
}

// A text without TySh data that its transform() rotates (Figma): the
// rotation in degrees (y down, clockwise), nullopt when the text is not
// rotated or comes from Photoshop (whose rotation is handled with TySh)
std::optional<qreal> importedTextRotation(const QPsdTextLayerItem *text)
{
    if (hasTypeToolTransform(text))
        return std::nullopt;
    const QTransform m = text->transform();
    if (qFuzzyIsNull(m.m12()) && qFuzzyIsNull(m.m21()))
        return std::nullopt;
    return text->rotationAngle();
}

// True when the linear part of a text transform is a pure rotation (no
// scale, skew or mirror), which Item.rotation expresses exactly
bool isRigidRotation(const QTransform &m)
{
    constexpr qreal eps = 0.01;
    return qAbs(std::hypot(m.m11(), m.m12()) - 1) < eps && qAbs(std::hypot(m.m21(), m.m22()) - 1) < eps
        && qAbs(m.m11() * m.m21() + m.m12() * m.m22()) < eps && m.m11() * m.m22() - m.m12() * m.m21() > 0;
}

// The font as the exported Text draws it: without hinting
// (useGrayscaleTextAntialiasing()), so what is measured with it is what is
// drawn, however the font configuration of the exporting machine hints
QFont unhinted(QFont font)
{
    font.setHintingPreference(QFont::PreferNoHinting);
    return font;
}

// Font metrics of a run at the pixel size the Text gets, in whole pixels.
// Hinted font engines (FreeType with fontconfig on Linux) round the ascent
// and descent up to whole pixels; unhinted ones (FreeType on macOS) report
// them unrounded. Round them up here, so the generated geometry does not
// depend on the engine.
struct RunMetrics
{
    explicit RunMetrics(const QFont &font) : fm(unhinted(font)) {}
    qreal ascent() const { return std::ceil(fm.ascent() - 1.0 / 64); }
    qreal descent() const { return std::ceil(fm.descent() - 1.0 / 64); }
    qreal lineSpacing() const { return std::round(fm.lineSpacing()); }
    qreal horizontalAdvance(const QString &text) const { return std::round(fm.horizontalAdvance(text)); }
    QFontMetricsF fm;
};

// Colour bitmap fonts (CBDT or sbix strikes, e.g. Noto Color Emoji): the
// em Photoshop draws them at over the em Qt draws them at. Photoshop scales
// a glyph by the size over the head table's unitsPerEm (the glyph's advance
// is the hmtx one), Qt by the size over the strike's bitmap height (128 for
// the 109 ppem strike of Noto Color Emoji), which draws the emoji of
// text/emoji.psd about 15% small. Measured on the glyphs of `text`, 1 for
// outline fonts.
qreal bitmapFontEmScale(const QFont &font, const QString &text)
{
    constexpr int probeSize = 128;
    QFont probe = unhinted(font);
    probe.setPixelSize(probeSize);
    const QRawFont raw = QRawFont::fromFont(probe);
    if (!raw.isValid() || (raw.fontTable("CBDT").isEmpty() && raw.fontTable("sbix").isEmpty()))
        return 1.0;
    const QByteArray head = raw.fontTable("head");
    const QByteArray hhea = raw.fontTable("hhea");
    const QByteArray hmtx = raw.fontTable("hmtx");
    if (head.size() < 20 || hhea.size() < 36)
        return 1.0;
    const quint16 unitsPerEm = qFromBigEndian<quint16>(head.constData() + 18);
    const quint16 metricCount = qFromBigEndian<quint16>(hhea.constData() + 34);
    if (unitsPerEm == 0 || metricCount == 0 || hmtx.size() < 4 * metricCount)
        return 1.0;
    for (const quint32 glyph : raw.glyphIndexesForString(text)) {
        if (glyph == 0)
            continue;
        const quint32 entry = std::min<quint32>(glyph, metricCount - 1);
        const quint16 units = qFromBigEndian<quint16>(hmtx.constData() + 4 * entry);
        const QList<QPointF> advances = raw.advancesForGlyphIndexes(QList<quint32> { glyph });
        if (units == 0 || advances.isEmpty() || !(advances.first().x() > 0))
            continue;
        const qreal scale = units * qreal(probeSize) / unitsPerEm / advances.first().x();
        return scale > 0.5 && scale < 2.0 ? scale : 1.0;
    }
    return 1.0;
}

// The pixel size a run's Text gets, before fontScaleFactor: the run's size,
// corrected for colour bitmap fonts (bitmapFontEmScale())
qreal runPixelSize(const QPsdTextLayerItem::Run &run)
{
    return run.font.pointSizeF() * bitmapFontEmScale(run.font, run.text);
}

RunMetrics runMetrics(const QPsdTextLayerItem::Run &run)
{
    QFont font = run.font;
    font.setPixelSize(std::max(1, qRound(runPixelSize(run))));
    return RunMetrics(font);
}

// Photoshop's line advance of a run: the leading set in Photoshop, or the
// auto leading ratio times the font size
qreal runLeading(const QPsdTextLayerItem::Run &run)
{
    if (run.lineHeight > 0)
        return run.lineHeight;
    if (run.autoLeading > 0)
        return run.autoLeading * run.font.pointSizeF();
    return runMetrics(run).lineSpacing();
}

// Distance from the top of a paragraph text's box to its first baseline.
// Photoshop puts it one ascender height, the height of the "d" glyph, below
// the top, as QPsdView does (ascenderHeight() in
// src/psdwidget/qpsdtextitem.cpp); one cap height for a font without a "d".
// 0.75 em for Roboto, the only font of the psd-zoo files that show it.
qreal firstBaselineOffset(const QPsdTextLayerItem::Run &run)
{
    const qreal fontSize = run.font.pointSizeF();
    QFont font = unhinted(run.font);
    font.setPixelSize(std::max(1, qRound(fontSize)));
    QRawFont raw = QRawFont::fromFont(font);
    if (raw.isValid() && raw.unitsPerEm() > 0) {
        const QList<quint32> glyphs = raw.glyphIndexesForString(u"d"_s);
        if (glyphs.size() == 1 && glyphs.first() != 0) {
            // Measured at one unit per pixel, so grid fitting does not round it
            raw.setPixelSize(raw.unitsPerEm());
            const qreal height = -raw.boundingRect(glyphs.first()).top() * fontSize / raw.unitsPerEm();
            if (height > 0)
                return height;
        }
    }
    return QFontMetricsF(font).capHeight();
}

// True when a run draws emoji: Photoshop draws them from a color emoji font
// (e.g. NotoColorEmoji-SVG)
bool hasEmoji(const QPsdTextLayerItem *text)
{
    const auto isEmoji = [](char32_t c) {
        return (c >= 0x1F000 && c <= 0x1FAFF) || (c >= 0x2600 && c <= 0x27BF);
    };
    for (const auto &run : text->runs()) {
        if (run.originalFontName.contains("Emoji"_L1, Qt::CaseInsensitive))
            return true;
        const auto ucs = run.text.toUcs4();
        if (std::any_of(ucs.cbegin(), ucs.cend(), isEmoji))
            return true;
    }
    return false;
}

// A run with a vertical scale, drawn at its scaled size: the glyphs are
// rasterized at the height Photoshop draws them (a Scale of the Text would
// stretch the bitmaps of native text) and only narrowed or widened by the
// remaining horizontal scale. The line advance stays Photoshop's leading of
// the unscaled run.
QPsdTextLayerItem::Run verticallyScaledRun(const QPsdTextLayerItem::Run &run, qreal leading)
{
    const qreal vs = run.verticalScale;
    if (!(vs > 0) || qFuzzyCompare(vs, 1.0))
        return run;
    QPsdTextLayerItem::Run ret = run;
    const qreal hs = run.horizontalScale > 0 ? run.horizontalScale : 1.0;
    ret.font.setPointSizeF(run.font.pointSizeF() * vs);
    ret.horizontalScale = hs / vs;
    ret.verticalScale = 1.0;
    ret.lineHeight = leading;
    if (run.font.letterSpacingType() == QFont::AbsoluteSpacing)
        ret.font.setLetterSpacing(QFont::AbsoluteSpacing, run.font.letterSpacing() * vs);
    return ret;
}

// Photoshop's underline and strikeout, as fractions of the font size. Measured
// on the Photoshop composites of text/underline.psd (Roboto 36 px: rows 105.4
// to 107 under a baseline at 100) and text/strikethrough.psd (Roboto 30 px:
// rows 84.4 to 85.6 over a baseline at 100). Neither is where the font's own
// metrics put the line.
// The thicknesses reproduce the ink of the composite, which Photoshop's text
// gamma lightens at partly covered rows. In the text layers' own pixels the
// lines are as thick as the font's (1.75 and 1.5 px, see appendDecorations() in
// src/psdwidget/qpsdtextitem.cpp); drawn that way they match the composites
// less well, but no larger size is there to compare.
constexpr qreal underlineTop = 0.15;              // below the baseline
constexpr qreal underlineThickness = 1.6 / 36;
constexpr qreal strikeoutCentre = 0.5;            // above the baseline
constexpr qreal strikeoutThickness = 0.04;

// Width of a line of the text a Text element draws, in the element's pixels
qreal elementTextWidth(const QVariantHash &properties, const QFont &runFont, const QString &line)
{
    QFont font = unhinted(runFont);
    font.setPixelSize(std::max(1, properties.value(u"font.pixelSize"_s).toInt()));
    font.setLetterSpacing(QFont::AbsoluteSpacing, properties.value(u"font.letterSpacing"_s).toDouble());
    const QString capitalization = properties.value(u"font.capitalization"_s).toString();
    if (capitalization == "Font.AllUppercase"_L1)
        font.setCapitalization(QFont::AllUppercase);
    else if (capitalization == "Font.SmallCaps"_L1)
        font.setCapitalization(QFont::SmallCaps);
    const QString features = properties.value(u"font.features"_s).toString();
    for (const char *tag : { "cpsp", "smcp" }) {
        if (features.contains(QLatin1StringView(tag)))
            font.setFeature(*QFont::Tag::fromString(QLatin1StringView(tag)), 1);
    }
    return QFontMetricsF(font).horizontalAdvance(line);
}

QString qmlString(const QString &text)
{
    QString escaped = text;
    escaped.replace(u'\\', "\\\\"_L1);
    escaped.replace(u'"', "\\\""_L1);
    escaped.replace(u'\n', "\\n"_L1);
    escaped.remove(u'\r');
    return escaped;
}

// The marker font of a list item run, at the whole pixel size a Text draws
QFont listMarkerPixelFont(const QPsdTextLayerItem::Run &run)
{
    QFont font = run.listMarkerFont;
    font.setPixelSize(std::max(1, qRound(run.listMarkerFont.pointSizeF())));
    return unhinted(font);
}

// Width of the marker of a list item run. Bullets are drawn about as wide
// as "•" whatever the glyph (QPsdTextLayerItem::Run::listBullet).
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

// Where the markers and the text of the list items of a text layer start,
// as offsets from the paragraph start, in Photoshop's way: the item text of
// a list starts at the widest marker of the list plus the list gap; the
// marker sits at the paragraph start for a top-level list. A nested list's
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

// Photoshop's Warp Text, drawn at runtime: the element (a Text, or the Item
// holding the Texts of several runs) is rendered unwarped into a layer and a
// ShaderEffect, the first layer.effect of the element, draws that texture
// on a GridMesh whose vertices textwarp.vert.qsb moves along the bicubic
// patch of QPsdTextWarp (its 16 control points, mapped from text space into
// the element). Nothing is written to an image: the Text stays live.
// layer.sourceRect is the rectangle of the unwarped and the warped text
// together, so the texture holds all of the glyphs. The effect item has
// the geometry of the element (Qt Quick does not grow it to the
// sourceRect); the shader places the vertices by their texture coordinate.
// The software scene graph runs no ShaderEffect: the layer is off there and
// the text shows flat.
// Left out and reported: the warp in NoGPU and Qt for MCUs (no shader), a
// warp QPsdTextWarp has no geometry for (its unsupportedReason()), and a
// warp of rotated, skewed or glyph-scaled text, whose element carries a
// transform the layer texture does not include.
bool QPsdQmlExporterPlugin::applyTextWarp(const QPsdTextLayerItem *text, Element *element, const QRectF &itemRect) const
{
    const QPsdTextWarp warp = text->textWarp();
    if (effectMode() == NoGPU || !supportsFontFamily()) {
        reportUnsupported(text, u"text warp"_s);
        return false;
    }
    if (!warp.isSupported()) {
        const QString reason = warp.unsupportedReason();
        reportUnsupported(text, reason.isEmpty() ? u"text warp"_s : reason);
        return false;
    }
    const QTransform tm = text->transform();
    const bool transformed = !qFuzzyIsNull(tm.m12()) || !qFuzzyIsNull(tm.m21())
        || element->properties.contains("rotation"_L1)
        || std::any_of(element->children.cbegin(), element->children.cend(),
            [](const Element &child) { return child.type.startsWith("transform:"_L1); });
    const QRectF textBox = warp.box();
    const QList<QPointF> controlPoints = warp.controlPoints();
    if (transformed || controlPoints.size() != 16 || textBox.isEmpty() || itemRect.isEmpty()) {
        reportUnsupported(text, u"text warp"_s);
        return false;
    }

    // Text space to the element's pixels
    const auto toItem = [&](const QPointF &point) {
        const QPointF d = tm.map(point) - itemRect.topLeft();
        return QPointF(d.x() * horizontalScale, d.y() * verticalScale);
    };
    const QRectF box = QRectF(toItem(textBox.topLeft()), toItem(textBox.bottomRight())).normalized();
    if (box.width() < 1 || box.height() < 1) {
        reportUnsupported(text, u"text warp"_s);
        return false;
    }
    // Where the warped box lies
    QRectF warped;
    const int samples = 32;
    for (int j = 0; j <= samples; ++j) {
        for (int i = 0; i <= samples; ++i) {
            const QPointF p = toItem(warp.map(QPointF(textBox.x() + textBox.width() * i / samples,
                                                      textBox.y() + textBox.height() * j / samples)));
            warped |= QRectF(p, QSizeF(0.001, 0.001));
        }
    }
    // Ink outside the box (overhangs, and metrics of the target's font that
    // differ from Photoshop's): the element's own rectangle and a margin
    const qreal pad = std::ceil(std::max(4.0, box.height() * 0.25));
    const QRectF item(0, 0, itemRect.width() * horizontalScale, itemRect.height() * verticalScale);
    const QRectF unwarped = (item | box).adjusted(-pad, -pad, pad, pad);
    // The margin's ink moves with the polynomials continued, which stretch
    // it at most a few times
    const QRect source = (unwarped | warped.adjusted(-3 * pad, -3 * pad, 3 * pad, 3 * pad)).toAlignedRect();

    const auto number = [](qreal value) { return QString::number(std::round(value * 1000) / 1000); };
    Element effect;
    effect.type = "ShaderEffect";
    effect.properties.insert("vertexShader", u"\"textwarp.vert.qsb\""_s);
    effect.properties.insert("fragmentShader", u"\"textwarp.frag.qsb\""_s);
    effect.properties.insert("property real hDistortion", warp.horizontalDistortion() / 100.0);
    effect.properties.insert("property point reach", u"Qt.point(%1, %2)"_s
        .arg(number((box.left() - unwarped.left()) / box.width()),
             number((box.top() - unwarped.top()) / box.height())));
    effect.properties.insert("property vector4d box", u"Qt.vector4d(%1, %2, %3, %4)"_s
        .arg(number(box.x()), number(box.y()), number(box.width()), number(box.height())));
    effect.properties.insert("property vector4d sourceRect", u"Qt.vector4d(%1, %2, %3, %4)"_s
        .arg(source.x()).arg(source.y()).arg(source.width()).arg(source.height()));
    for (int j = 0; j < 4; ++j) {
        for (int half = 0; half < 2; ++half) {
            const QPointF a = toItem(controlPoints.at(j * 4 + half * 2));
            const QPointF b = toItem(controlPoints.at(j * 4 + half * 2 + 1));
            effect.properties.insert(u"property vector4d row%1%2"_s.arg(j).arg(half ? u"cd"_s : u"ab"_s),
                u"Qt.vector4d(%1, %2, %3, %4)"_s.arg(number(a.x()), number(a.y()), number(b.x()), number(b.y())));
        }
    }
    // A vertex every few pixels: the patch is drawn as straight pieces
    Element mesh;
    mesh.type = "mesh: GridMesh";
    mesh.properties.insert("resolution", u"Qt.size(%1, %2)"_s
        .arg(std::clamp(source.width() / 4, 16, 256)).arg(std::clamp(source.height() / 4, 8, 128)));
    effect.children.append(mesh);

    element->properties.insert("layer.sourceRect", u"Qt.rect(%1, %2, %3, %4)"_s
        .arg(source.x()).arg(source.y()).arg(source.width()).arg(source.height()));
    element->properties.insert("layer.smooth", true);
    if (element->layers.isEmpty() && !element->properties.contains(u"layer.enabled"_s))
        element->properties.insert("layer.enabled", innerGlowLayerEnabled);
    element->layers.prepend(effect);
    m_needsTextWarpShader = true;
    return true;
}

bool QPsdQmlExporterPlugin::outputText(const QModelIndex &textIndex, Element *element, ImportData *imports) const
{
    const QPsdTextLayerItem *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    const QPsdAbstractLayerItem *textLayer = text;
    if (!text) {
        qWarning() << "Invalid text layer item for index" << textIndex;
        return false;
    }
    // Effects of the text that a Text item does not draw (stroke, glows,
    // satin, bevel, gradient overlay, ...) are left out and reported
    reportUnsupportedEffects(textLayer);
    // So are paragraph indents and spacing, where they would move something
    {
        const auto softBreaks = text->softLineBreaks();
        struct Line { qsizetype run; int paragraph; bool blank; };
        QList<Line> lines;
        qsizetype position = 0;
        int paragraph = 0;
        int lastParagraph = 0; // the last one with something to draw
        const auto textRuns = text->runs();
        for (qsizetype r = 0; r < textRuns.size(); ++r) {
            const QStringList parts = textRuns.at(r).text.split(u'\n');
            for (qsizetype i = 0; i < parts.size(); ++i) {
                if (i > 0 && !softBreaks.contains(position++))
                    ++paragraph;
                position += parts.at(i).size();
                // A run that ends with a line break has nothing on the next line
                if (i > 0 && i + 1 == parts.size() && parts.at(i).isEmpty())
                    continue;
                const bool blank = parts.at(i).trimmed().isEmpty();
                if (!blank)
                    lastParagraph = paragraph;
                lines.append({ r, paragraph, blank });
            }
        }
        for (const Line &line : std::as_const(lines)) {
            if (line.paragraph > lastParagraph)
                continue;
            const auto &run = textRuns.at(line.run);
            const auto report = [&](qreal value, const QString &attribute) {
                if (!qFuzzyIsNull(value))
                    reportUnsupported(textLayer, attribute);
            };
            if (!line.blank) {
                report(run.firstLineIndent, u"paragraph first line indent"_s);
                report(run.startIndent, u"paragraph start indent"_s);
                report(run.endIndent, u"paragraph end indent"_s);
            }
            // Space before the first and after the last paragraph moves nothing
            if (line.paragraph > 0)
                report(run.spaceBefore, u"paragraph space before"_s);
            if (line.paragraph < lastParagraph)
                report(run.spaceAfter, u"paragraph space after"_s);
        }
    }
    // Warped text stays a Text. Point text laid out as Photoshop does is
    // bent at runtime by a shader (applyTextWarp()); the other layouts
    // (rotated or vertical text, paragraph text, Qt for MCUs) leave the
    // warp out and report it.
    bool warpHandled = !text->isWarped();
    const auto reportWarp = qScopeGuard([&] {
        if (!warpHandled)
            reportUnsupported(textLayer, u"text warp"_s);
    });
    // Emoji stay characters of the Text. Qt Quick draws them through its
    // font fallback (a color emoji font of the target). The fonts of Qt for
    // MCUs (no font.family, no fallback to a color emoji font) cannot draw
    // them, so the glyphs are reported there.
    if (!supportsFontFamily() && hasEmoji(text))
        reportUnsupported(textLayer, u"emoji glyphs"_s);

    // A Text has no anti-aliasing methods, so Strong is reported. None is
    // not mapped to antialiasing: false but reported too: the glyph
    // cache of Qt Quick's GPU renderer places a 1-bit glyph by the floor of
    // its left bearing though its bitmap starts at the rounded one, which
    // moves some letters (N, o, A, but not h or r) a pixel left. No position
    // of the Text corrects that, so anti-aliased glyphs are closer.
    if (supportsFontFamily()) {
        const auto method = text->antiAliasMethod();
        if (method == QPsdTextLayerItem::AntiAliasMethod::None)
            reportUnsupported(textLayer, u"anti-aliasing None"_s);
        else if (method == QPsdTextLayerItem::AntiAliasMethod::Strong)
            reportUnsupported(textLayer, u"anti-aliasing Strong"_s);
    }

    const bool translatable = model()->layerHint(textIndex).properties.contains("translatable"_L1);
    auto formatText = [translatable](const QString &literal) {
        return translatable ? u"qsTr(\"%1\")"_s.arg(literal) : u"\"%1\""_s.arg(literal);
    };
    // Turns a text element placed at the top left corner of its rotated box
    // (importedTextRotation()) about that corner. outputBase() places it at
    // whole pixels: `fraction` is the rounded-off part, given back as a
    // Translate (applied after the rotation, in the parent's frame) so the
    // corner lands where transform() maps it.
    auto applyImportedTextRotation = [&](Element *textElement, qreal angle, const QPointF &fraction) {
        textElement->properties.insert("transformOrigin", "Item.TopLeft"_L1);
        textElement->properties.insert("rotation", angle);
        const bool hasTransform = std::any_of(textElement->children.cbegin(), textElement->children.cend(),
            [](const Element &child) { return child.type.startsWith("transform:"_L1); });
        if (!hasTransform && !fraction.isNull()) {
            Element translate;
            translate.type = "transform: Translate";
            translate.properties.insert("x", std::round(fraction.x() * horizontalScale * 1000) / 1000);
            translate.properties.insert("y", std::round(fraction.y() * verticalScale * 1000) / 1000);
            textElement->children.append(translate);
        }
    };
    const auto runs = text->runs();
    if (runs.isEmpty()) {
        element->type = "Text";
        if (!outputBase(textIndex, element, imports, text->bounds().toRect()))
            return false;
        element->properties.insert("text", formatText(QString()));
        element->properties.insert("color", "\"#000000\"");
        return true;
    }
    // List items: the geometry of the markers and the text of each list,
    // and the marker of an item run drawn as a child of the Text of the
    // item's first line, which sits on the line's first baseline
    const bool hasList = supportsFontFamily()
        && std::any_of(runs.cbegin(), runs.cend(), [](const auto &run) { return run.listId >= 0; });
    const QHash<int, ListGeometry> geometries = hasList ? listGeometries(runs) : QHash<int, ListGeometry>();
    auto appendListMarker = [&](Element *textElement, const QPsdTextLayerItem::Run &run, qreal markerX) {
        const QString color = colorOrBinding(textLayer, u"fill"_s, run.color, imports);
                const QFont markerFont = listMarkerPixelFont(run);
        QtPsdGui::BulletShape shape;
        if (run.listBullet) {
            const bool bold = run.fauxBold || run.font.bold()
                || run.originalFontName.contains("Bold"_L1, Qt::CaseInsensitive);
            shape = QtPsdGui::bulletShape(run.listMarker.at(0), run.listMarkerFont.pointSizeF(), bold);
        }
        Element marker;
        if (shape.kind != QtPsdGui::BulletShapeKind::None) {
            // Photoshop's bullet shapes, centred in the marker column at
            // a fixed height over the baseline
            const qreal bulletAdvance = QFontMetricsF(markerFont).horizontalAdvance(QChar(0x2022));
            const qreal size = shape.size * fontScaleFactor;
            marker.type = "Rectangle";
            marker.properties.insert("x", markerX + (bulletAdvance / 2 + shape.dx) * horizontalScale - size / 2);
            marker.properties.insert("y", u"parent.baselineOffset + %1"_s
                .arg(shape.dy * verticalScale - size / 2));
            marker.properties.insert("width", size);
            marker.properties.insert("height", size);
            marker.properties.insert("antialiasing", true);
            if (shape.kind != QtPsdGui::BulletShapeKind::Square)
                marker.properties.insert("radius", size / 2);
            if (shape.kind == QtPsdGui::BulletShapeKind::Ring) {
                marker.properties.insert("color", "\"transparent\""_L1);
                marker.properties.insert("border.width", shape.stroke * fontScaleFactor);
                marker.properties.insert("border.color", color);
            } else {
                marker.properties.insert("color", color);
            }
        } else {
            qreal pixelSize = markerFont.pixelSize();
            if (run.listBullet) {
                // A bullet glyph wider than "•" is drawn smaller
                const QFontMetricsF mfm(markerFont);
                const qreal advance = mfm.horizontalAdvance(run.listMarker);
                const qreal bulletAdvance = mfm.horizontalAdvance(QChar(0x2022));
                if (advance > bulletAdvance && bulletAdvance > 0)
                    pixelSize *= bulletAdvance / advance;
            }
            marker.type = "Text";
            marker.properties.insert("renderType", "Text.NativeRendering"_L1);
            marker.properties.insert("text", u"\"%1\""_s.arg(qmlString(run.listMarker)));
            marker.properties.insert("font.family", u"\"%1\""_s.arg(markerFont.family()));
            marker.properties.insert("font.pixelSize", std::round(pixelSize * fontScaleFactor));
            if (markerFont.bold())
                marker.properties.insert("font.bold", true);
            if (markerFont.italic())
                marker.properties.insert("font.italic", true);
            marker.properties.insert("color", color);
            marker.properties.insert("x", markerX);
            marker.properties.insert("y", "parent.baselineOffset - baselineOffset"_L1);
        }
        textElement->children.append(marker);
    };

    // Qt Quick point text: lay it out as Photoshop does. Qt for MCUs, whose
    // Text has no font.family (nor renderType, style, transforms or fixed
    // line heights), and paragraph text keep the layout below.
    const bool isParagraph = text->textType() == QPsdTextLayerItem::TextType::ParagraphText;
    if (supportsFontFamily() && !isParagraph) {
        const QList<qreal> trackings = runTrackings(text);

        // The text of each run, with the whitespace around the whole text
        // trimmed (but not the spaces between runs)
        struct Span {
            QPsdTextLayerItem::Run run;
            std::optional<qreal> tracking;
            QString text;
            // The run is drawn at its vertically scaled size
            // (verticallyScaledRun())
            bool verticallyScaled = false;
        };
        QList<Span> spans;
        for (qsizetype i = 0; i < runs.size(); ++i) {
            std::optional<qreal> tracking;
            if (trackings.size() == runs.size())
                tracking = trackings.at(i);
            const auto &run = runs.at(i);
            const auto scaledRun = verticallyScaledRun(run, runLeading(run));
            spans.append({ scaledRun, tracking, run.text, scaledRun.verticalScale != run.verticalScale });
        }
        while (spans.size() > 1 && spans.first().text.trimmed().isEmpty())
            spans.removeFirst();
        while (spans.size() > 1 && spans.last().text.trimmed().isEmpty())
            spans.removeLast();
        {
            QString &first = spans.first().text;
            qsizetype i = 0;
            while (i < first.size() && first.at(i).isSpace())
                i++;
            first.remove(0, i);
            QString &last = spans.last().text;
            i = last.size();
            while (i > 0 && last.at(i - 1).isSpace())
                i--;
            last.truncate(i);
        }

        // Properties of a Text for a span. originX and baseline are the
        // point (in the Text) horizontal and vertical scale and faux italic
        // keep in place.
        auto applySpan = [&](Element *textElement, const Span &span, qreal originX, qreal baseline) {
            const auto &run = span.run;
            const qreal fontSize = run.font.pointSizeF();
            textElement->properties.insert("renderType", "Text.NativeRendering"_L1);
            textElement->properties.insert("font.family", u"\"%1\""_s.arg(run.font.family()));
            textElement->properties.insert("font.pixelSize", std::round(runPixelSize(run) * fontScaleFactor));
            // Faux bold keeps the face: Photoshop strokes its glyphs
            const int weight = run.font.weight();
            if (weight == QFont::Bold)
                textElement->properties.insert("font.bold", true);
            else if (weight != QFont::Normal && weight != 0)
                textElement->properties.insert("font.weight", weight);
            // Faux italic slants the upright glyphs (see the transform below)
            if (run.font.italic())
                textElement->properties.insert("font.italic", true);
            insertCaps(textElement->properties, run.font, run.fontCaps, span.text);

            qreal letterSpacing = 0;
            if (span.tracking) {
                letterSpacing = *span.tracking / 1000.0 * fontSize;
            } else if (run.font.letterSpacingType() == QFont::AbsoluteSpacing) {
                letterSpacing = run.font.letterSpacing();
            } else if (run.font.letterSpacingType() == QFont::PercentageSpacing) {
                // Figma importer stores 100+value; Qt default is 0
                const qreal ls = run.font.letterSpacing();
                if (ls > 0.01 && qAbs(ls - 100.0) > 0.01)
                    letterSpacing = ls - 100.0;
            }
            if (run.fauxBold)
                letterSpacing += fauxBoldAdvance * fontSize;
            if (qAbs(letterSpacing) > 0.01)
                textElement->properties.insert("font.letterSpacing", letterSpacing * fontScaleFactor);

            const QString color = colorOrBinding(textLayer, u"fill"_s, run.color, imports);
            textElement->properties.insert("color", color);
            if (run.fauxBold) {
                textElement->properties.insert("style", "Text.Outline"_L1);
                if (color.startsWith(u'"')) {
                    QColor outline = run.color;
                    outline.setAlphaF(outline.alphaF() * fauxBoldOutlineOpacity);
                    textElement->properties.insert("styleColor", u"\"%1\""_s.arg(outline.name(QColor::HexArgb)));
                } else {
                    textElement->properties.insert("styleColor", u"Qt.rgba(%1.r, %1.g, %1.b, %1.a * %2)"_s
                        .arg(color).arg(fauxBoldOutlineOpacity));
                }
            }

            const qreal hs = run.horizontalScale > 0 ? run.horizontalScale : 1.0;
            const qreal vs = run.verticalScale > 0 ? run.verticalScale : 1.0;
            const qreal shear = (run.fauxItalic && !run.font.italic()) ? fauxItalicShear : 0.0;
            const qreal ox = originX * horizontalScale;
            const qreal oy = baseline * verticalScale;
            if (shear != 0) {
                // Scale about (ox, oy), then slant about the baseline
                Element transform;
                transform.type = "transform: Matrix4x4";
                transform.properties.insert("matrix", u"Qt.matrix4x4(%1, %2, 0, %3, 0, %4, 0, %5, 0, 0, 1, 0, 0, 0, 0, 1)"_s
                    .arg(hs).arg(-shear * vs).arg(ox - hs * ox + shear * vs * oy).arg(vs).arg(oy - vs * oy));
                textElement->children.append(transform);
            } else if (hs != 1.0 || vs != 1.0) {
                Element transform;
                transform.type = "transform: Scale";
                if (hs != 1.0) {
                    transform.properties.insert("xScale", hs);
                    if (ox != 0)
                        transform.properties.insert("origin.x", ox);
                }
                if (vs != 1.0) {
                    transform.properties.insert("yScale", vs);
                    transform.properties.insert("origin.y", oy);
                }
                textElement->children.append(transform);
            }
        };

        // The underline and strikeout of a span, which the font would draw at
        // its own place: Rectangles in the Text, so they follow its color,
        // transform and effects. Point text does not wrap, so its lines are
        // known here. `leading` is the distance of the lines of the Text.
        // The glyphs of an upright Text at whole pixels sit on the pixel row
        // nearest to their baseline (`wholePixels`).
        auto addDecorationLines = [&](Element *textElement, const Span &span, qreal leading, bool wholePixels) {
            const auto &run = span.run;
            if (!run.underline && !run.strikethrough)
                return;
            const qreal fontSize = run.font.pointSizeF() * fontScaleFactor;
            const auto number = [](qreal value) { return QString::number(std::round(value * 1000) / 1000); };
            const Qt::Alignment align = run.alignment & Qt::AlignHorizontal_Mask;
            const QStringList lines = span.text.split(u'\n');
            for (qsizetype i = 0; i < lines.size(); ++i) {
                if (lines.at(i).isEmpty())
                    continue;
                // The width of a single line is the one the Text has at runtime
                const QString width = lines.size() == 1 ? u"parent.implicitWidth"_s
                    : number(elementTextWidth(textElement->properties, run.font, lines.at(i)));
                QString baseline = u"parent.baselineOffset"_s;
                if (i > 0)
                    baseline += " + "_L1 + number(i * leading * fontScaleFactor);
                if (wholePixels)
                    baseline = u"Math.round(%1)"_s.arg(baseline);
                const auto addLine = [&](qreal top, qreal thickness) {
                    Element line;
                    line.type = "Rectangle";
                    // The edges lie between pixels, as Photoshop's do
                    line.properties.insert("antialiasing", true);
                    line.properties.insert("color", "parent.color"_L1);
                    if (align == Qt::AlignRight)
                        line.properties.insert("x", u"parent.width - width"_s);
                    else if (align == Qt::AlignHCenter)
                        line.properties.insert("x", u"(parent.width - width) / 2"_s);
                    line.properties.insert("y", u"%1 %2 %3"_s.arg(baseline, top < 0 ? u"-"_s : u"+"_s,
                                                                  number(qAbs(top))));
                    line.properties.insert("width", width);
                    line.properties.insert("height", number(thickness));
                    textElement->children.append(line);
                };
                if (run.underline)
                    addLine(underlineTop * fontSize, underlineThickness * fontSize);
                if (run.strikethrough)
                    addLine(-(strikeoutCentre + strikeoutThickness / 2) * fontSize, strikeoutThickness * fontSize);
            }
        };

        const auto &firstRun = spans.first().run;
        const Qt::Alignment hAlign = firstRun.alignment & Qt::AlignHorizontal_Mask;
        const QRectF bounds = text->bounds();

        // List items of point text get their markers and hanging indents in
        // the multi-run layout below, whatever their alignment
        const bool pointList = hasList && text->orientation() != Qt::Vertical;

        if (spans.size() == 1 && !pointList) {
            const auto &span = spans.first();
            const auto &run = span.run;
            const RunMetrics fm = runMetrics(run);
            const qreal leading = runLeading(run);
            const int lineCount = span.text.count(u'\n') + 1;
            const qreal hs = run.horizontalScale > 0 ? run.horizontalScale : 1.0;

            // Rotated (or skewed) text: QPsdTextLayerItem already sizes the
            // runs in document pixels (rotation-free axis length), so lay
            // the text out as is and rotate it about the text origin.
            // Text built without TySh (Figma) gives its rotation through
            // transform(); a quarter turn (m22 = 0) is rotated too.
            const QTransform tm = textTransform(text);
            const bool vertical = text->orientation() == Qt::Vertical;
            const bool importedRotation = importedTextRotation(text).has_value();
            if (importedRotation && !isRigidRotation(tm))
                reportUnsupported(textLayer, u"text transform scale, skew or mirror"_s);
            if (vertical || importedRotation
                || ((!qFuzzyIsNull(tm.m12()) || !qFuzzyIsNull(tm.m21())) && qAbs(tm.m22()) > 0.01)) {
                const Span &rotatedSpan = span;
                const auto &rotatedRun = rotatedSpan.run;
                const RunMetrics rfm = runMetrics(rotatedRun);
                const qreal rleading = runLeading(rotatedRun);
                qreal width = 0;
                for (const auto &line : span.text.split(u'\n'))
                    width = std::max(width, rfm.horizontalAdvance(line));
                const qreal height = rfm.ascent() + rfm.descent() + (lineCount - 1) * rleading;
                qreal originX = 0;
                if (hAlign == Qt::AlignRight)
                    originX = width;
                else if (hAlign == Qt::AlignHCenter)
                    originX = width / 2;
                // The point of the Text that lands on the text origin
                const QPointF pivot(originX, rfm.ascent() + rotatedRun.baselineShift);
                // Vertical Latin text is the horizontal line turned 90
                // degrees clockwise
                const qreal angle = std::atan2(tm.m12(), tm.m11()) + (vertical ? M_PI / 2 : 0.0);
                const QPointF rotatedPivot(pivot.x() * std::cos(angle) - pivot.y() * std::sin(angle),
                                           pivot.x() * std::sin(angle) + pivot.y() * std::cos(angle));
                QRectF rect(text->textOrigin() - rotatedPivot, QSizeF(width, height));
                if (vertical) {
                    // Photoshop centres the line (ascent plus descent) on the
                    // text origin across the column and starts it at the top
                    // of the layer. The turned box's top left corner is the
                    // top right corner of the line.
                    rect.moveTopLeft(QPointF(text->textOrigin().x() + height / 2, text->rect().top()));
                }

                element->type = "Text";
                if (!outputBase(textIndex, element, imports, rect.toRect()))
                    return false;
                element->properties.insert("text", formatText(qmlString(span.text)));
                element->properties.insert("horizontalAlignment",
                    horizontalAlignmentString(run.alignment, {"Text.AlignLeft"_L1, "Text.AlignRight"_L1, "Text.AlignHCenter"_L1, "Text.AlignJustify"_L1}));
                element->properties.insert("verticalAlignment", "Text.AlignTop"_L1);
                if (lineCount > 1) {
                    element->properties.insert("lineHeightMode", "Text.FixedHeight"_L1);
                    element->properties.insert("lineHeight", rleading * fontScaleFactor);
                }
                element->properties.insert("transformOrigin", "Item.TopLeft"_L1);
                element->properties.insert("rotation", qRadiansToDegrees(angle));
                applySpan(element, rotatedSpan, originX, rfm.ascent());
                addDecorationLines(element, rotatedSpan, rleading, false);

                // outputBase() places the Text at whole pixels. Rotated
                // glyphs are not pixel aligned anyway: move the Text by
                // the rounded-off fraction too, so the baseline lands on
                // the text origin. Qt Quick applies `transform` after
                // `rotation`, in the parent's frame. Skipped when
                // applySpan() already set a transform (scale, faux italic).
                const QPointF fraction = rect.topLeft() - rect.toRect().topLeft();
                const bool hasTransform = std::any_of(element->children.cbegin(), element->children.cend(),
                    [](const Element &child) { return child.type.startsWith("transform:"_L1); });
                if (!hasTransform && !fraction.isNull()) {
                    Element translate;
                    translate.type = "transform: Translate";
                    translate.properties.insert("x", std::round(fraction.x() * horizontalScale * 1000) / 1000);
                    translate.properties.insert("y", std::round(fraction.y() * verticalScale * 1000) / 1000);
                    element->children.append(translate);
                }
                return true;
            }

            // The first baseline lies at the text origin. A single line
            // keeps the box of computeTextBounds(); further lines follow
            // at Photoshop's line advance.
            QRectF rect = computeTextBounds(text);
            if (lineCount > 1)
                rect.setHeight(fm.ascent() + fm.descent() + (lineCount - 1) * leading);
            if (span.verticallyScaled) {
                // The box of computeTextBounds(), for the scaled font
                QFont scaledFont = run.font;
                scaledFont.setPixelSize(qRound(run.font.pointSizeF()));
                const QFontMetrics sfm(unhinted(scaledFont));
                rect = QRectF(rect.x(), text->textOrigin().y() - sfm.ascent(), rect.width(),
                              lineCount > 1 ? fm.ascent() + fm.descent() + (lineCount - 1) * leading
                                            : sfm.height());
            }
            // The Text gets the unscaled width; the transform stretches it
            // around the alignment edge
            if (hs != 1.0) {
                const qreal width = rect.width() / hs;
                if (hAlign == Qt::AlignRight)
                    rect.setLeft(rect.right() - width);
                else if (hAlign == Qt::AlignHCenter)
                    rect.setLeft(rect.center().x() - width / 2);
                rect.setWidth(width);
            }
            // The Text is top aligned: it draws its first baseline one ascent,
            // to the nearest pixel, below the top of the box, whatever the
            // height of the box
            rect.moveTop(text->textOrigin().y() - std::round(fm.fm.ascent()) - run.baselineShift);

            element->type = "Text";
            if (!outputBase(textIndex, element, imports, rect.toRect()))
                return false;
            element->properties.insert("text", formatText(qmlString(span.text)));
            element->properties.insert("horizontalAlignment",
                horizontalAlignmentString(run.alignment, {"Text.AlignLeft"_L1, "Text.AlignRight"_L1, "Text.AlignHCenter"_L1, "Text.AlignJustify"_L1}));
            if (lineCount > 1) {
                element->properties.insert("lineHeightMode", "Text.FixedHeight"_L1);
                element->properties.insert("lineHeight", leading * fontScaleFactor);
            }
            element->properties.insert("verticalAlignment", "Text.AlignTop"_L1);
            qreal originX = 0;
            if (hAlign == Qt::AlignRight)
                originX = rect.width();
            else if (hAlign == Qt::AlignHCenter)
                originX = rect.width() / 2;
            applySpan(element, span, originX, fm.ascent());
            addDecorationLines(element, span, leading, true);
            // No clip on Text — the bbox is a layout hint, not a render
            // bound; clipping crops descenders when Qt's metrics differ
            // slightly from Photoshop's.
            if (!warpHandled) {
                warpHandled = true;
                applyTextWarp(text, element, rect.toRect());
            }
            return true;
        }

        // Point text with several runs: one row of Texts per line, aligned
        // on the text origin as Photoshop aligns the line, the Texts of a
        // row sharing the line's baseline
        struct Line {
            QList<Span> spans;
            qreal leading = 0;
            qreal ascent = 0;
            qreal descent = 0;
            // The line starts a list item: its marker is drawn on it
            bool marker = false;
        };
        QList<Line> lines(1);
        for (const auto &span : std::as_const(spans)) {
            const QStringList pieces = span.text.split(u'\n');
            for (qsizetype i = 0; i < pieces.size(); ++i) {
                if (i > 0)
                    lines.append(Line {});
                Line &line = lines.last();
                const RunMetrics fm = runMetrics(span.run);
                line.leading = std::max(line.leading, runLeading(span.run));
                line.ascent = std::max(line.ascent, fm.ascent());
                line.descent = std::max(line.descent, fm.descent());
                if (!pieces.at(i).isEmpty()) {
                    if (line.spans.isEmpty())
                        line.marker = i == 0 && pointList && !span.run.listMarker.isEmpty();
                    line.spans.append({ span.run, span.tracking, pieces.at(i) });
                }
            }
        }
        // Baseline of each line below the first one
        QList<qreal> baselines;
        qreal baseline = 0;
        qreal maxAscent = 0;
        for (qsizetype i = 0; i < lines.size(); ++i) {
            if (i > 0)
                baseline += lines.at(i).leading;
            baselines.append(baseline);
            maxAscent = std::max(maxAscent, lines.at(i).ascent);
        }

        element->type = "Item";
        QRectF rect(bounds.x(), text->textOrigin().y() - maxAscent,
                    bounds.width(), maxAscent + baseline + lines.last().descent);
        // Text built without TySh (Figma) and rotated by transform():
        // bounds() is in text space, where the text origin is (0, 0). Lay
        // the block out there and turn it about its top left corner, which
        // transform() maps into the document.
        const auto importedRotation = importedTextRotation(text);
        if (importedRotation) {
            if (!isRigidRotation(textTransform(text)))
                reportUnsupported(textLayer, u"text transform scale, skew or mirror"_s);
            rect.moveTopLeft(text->transform().map(QPointF(bounds.x(), -maxAscent)));
        }
        if (!outputBase(textIndex, element, imports, rect.toRect()))
            return false;
        if (importedRotation)
            applyImportedTextRotation(element, *importedRotation, rect.topLeft() - rect.toRect().topLeft());

        // The Item sits at whole pixels: what that leaves of the text origin
        const qreal itemFractionY = importedRotation ? 0.0 : rect.y() - rect.toRect().y();
        for (qsizetype i = 0; i < lines.size(); ++i) {
            const auto &line = lines.at(i);
            if (line.spans.isEmpty())
                continue;
            Element row;
            row.type = "Row";
            const Qt::Alignment lineAlign = line.spans.first().run.alignment & Qt::AlignHorizontal_Mask;
            switch (lineAlign) {
            case Qt::AlignRight:
                row.properties.insert("anchors.right", "parent.right"_L1);
                break;
            case Qt::AlignHCenter:
                row.properties.insert("anchors.horizontalCenter", "parent.horizontalCenter"_L1);
                break;
            default:
                break;
            }
            // Photoshop's baselines lie on whole pixels. Qt rounds the
            // position of a Text and its ascent separately, which moves the
            // baseline of a fractional row by a pixel.
            const qreal rowY = std::floor((baselines.at(i) + itemFractionY) * verticalScale + 0.5);
            if (rowY != 0)
                row.properties.insert("y", rowY);
            // Every line of a list item starts at the text after the marker
            const auto &listRun = line.spans.first().run;
            const ListGeometry listGeometry = pointList && listRun.listId >= 0
                ? geometries.value(listRun.listId) : ListGeometry();
            // Where the marker goes, relative to the start of the line's text
            qreal markerOffset = 0;
            if (lineAlign == Qt::AlignHCenter || lineAlign == Qt::AlignRight) {
                // Photoshop centres a list item's text on the text origin and
                // moves it right by the text column; a right-aligned line's
                // text keeps its right edge. The marker keeps its place
                // before the text.
                if (lineAlign == Qt::AlignHCenter && listGeometry.textX > 0) {
                    // Measured from the left edge of the Item: Qt rounds the
                    // centre of an Item with an odd width
                    row.properties.insert("anchors.horizontalCenter", "parent.left"_L1);
                    row.properties.insert("anchors.alignWhenCentered", false);
                    row.properties.insert("anchors.horizontalCenterOffset",
                        (text->textOrigin().x() + listGeometry.textX - rect.toRect().x()) * horizontalScale);
                }
                markerOffset = (listGeometry.markerX - listGeometry.textX) * horizontalScale;
            } else {
                const qreal listTextX = std::round(listGeometry.textX * horizontalScale);
                if (listTextX > 0)
                    row.properties.insert("x", listTextX);
                markerOffset = std::round(listGeometry.markerX * horizontalScale) - listTextX;
            }
            bool markerPending = line.marker && listRun.listId >= 0;
            for (const auto &span : line.spans) {
                Element textElement;
                textElement.type = "Text";
                textElement.properties.insert("text", formatText(qmlString(span.text)));
                // Baseline at maxAscent in the row
                textElement.properties.insert("y", u"%1 - baselineOffset"_s
                    .arg((maxAscent - span.run.baselineShift) * verticalScale));
                const qreal hs = span.run.horizontalScale > 0 ? span.run.horizontalScale : 1.0;
                // The Row places the Texts by their width: give them the
                // scaled one
                if (hs != 1.0)
                    textElement.properties.insert("width", u"implicitWidth * %1"_s.arg(hs));
                applySpan(&textElement, span, 0, runMetrics(span.run).ascent());
                // In a Row, whose Texts are as wide as their text: aligned left
                Span rowSpan = span;
                rowSpan.run.alignment = Qt::AlignLeft;
                addDecorationLines(&textElement, rowSpan, 0, false);
                if (markerPending) {
                    markerPending = false;
                    appendListMarker(&textElement, listRun, markerOffset);
                }
                row.children.append(textElement);
            }
            element->children.append(row);
        }
        if (!warpHandled && !importedRotation) {
            warpHandled = true;
            applyTextWarp(text, element, rect.toRect());
        }
        return true;
    }

    // List items of Qt Quick paragraph text get their markers and hanging
    // indents in the layout of several runs below
    const bool paragraphList = isParagraph && supportsFontFamily()
        && std::any_of(runs.cbegin(), runs.cend(), [](const auto &run) { return run.listId >= 0; });

    // Text built without TySh (Figma) and rotated by transform(): bounds()
    // and so computeTextBounds() are in text space (the box of paragraph
    // text at (0, 0); point text around its baseline anchor at (0, 0)).
    // The box keeps its size; it goes where transform() maps its top left
    // corner and is turned about that corner. Qt for MCUs has no rotation
    // of Text: there the box is centred on the rotated one, unrotated.
    const auto importedRotation = importedTextRotation(text);
    QRectF rotatedBox;
    if (importedRotation) {
        rotatedBox = computeTextBounds(text);
        if (!isParagraph)
            rotatedBox.translate(0, -text->textOrigin().y());
        const QPointF center = text->transform().map(rotatedBox.center());
        rotatedBox.moveTopLeft(text->transform().map(rotatedBox.topLeft()));
        if (!supportsFontFamily()) {
            reportUnsupported(textLayer, u"text rotation"_s);
            rotatedBox.moveCenter(center);
        } else if (!isRigidRotation(textTransform(text))) {
            reportUnsupported(textLayer, u"text transform scale, skew or mirror"_s);
        }
    }
    auto finishImportedRotation = [&](Element *textElement) {
        if (importedRotation && supportsFontFamily())
            applyImportedTextRotation(textElement, *importedRotation,
                                      rotatedBox.topLeft() - rotatedBox.toRect().topLeft());
    };

    // Paragraph text of a Photoshop file is laid out in its text box
    // (textFrame()): Photoshop puts the first baseline at a fixed distance
    // from the top of the box and the lines one leading apart, on whole
    // pixels. Text without TySh data (Figma) keeps bounds() and its own
    // vertical alignment; lists, rotated and vertical text keep the layout
    // below as it is.
    const QTransform boxTransform = textTransform(text);
    const bool photoshopBox = isParagraph && supportsFontFamily() && !paragraphList
        && hasTypeToolTransform(text) && !text->textFrame().isEmpty()
        && text->orientation() != Qt::Vertical
        && qFuzzyIsNull(boxTransform.m12()) && qFuzzyIsNull(boxTransform.m21());
    // Distance from the top of a Text to its first baseline, in pixels of the
    // document: a Text whose ascent and position add up to y draws the
    // baseline on the pixel row floor(y + 0.5), as Photoshop does
    auto boxTextAscent = [&](const QPsdTextLayerItem::Run &run) {
        QFont font = unhinted(run.font);
        font.setPixelSize(std::max(1, qRound(run.font.pointSizeF() * fontScaleFactor)));
        return QFontMetricsF(font).ascent() / verticalScale;
    };
    // The text box, moved to `top`
    auto photoshopBoxRect = [&](qreal top) {
        const QRectF frame = text->textFrame();
        return QRectF(frame.left(), top, frame.width(), frame.height()).toRect();
    };
    // Enough digits to keep a baseline halfway between two pixels there
    auto exactNumber = [](qreal value) { return QString::number(value, 'g', 12); };
    // The line breaks in the white space a text starts with. That white space
    // is trimmed, but in a Photoshop text box its empty lines push the text
    // down.
    auto leadingLineBreaks = [](const QString &string) {
        qsizetype breaks = 0;
        for (const QChar c : string) {
            if (!c.isSpace())
                break;
            if (c == u'\n')
                ++breaks;
        }
        return breaks;
    };

    // This layout (Qt for MCUs, and Qt Quick paragraph text) sets the font,
    // colour, decorations and letter spacing of each run only. What else
    // the text has is left out and reported.
    {
        if (text->orientation() == Qt::Vertical)
            reportUnsupported(textLayer, u"vertical text"_s);
        // A rotation or skew of Photoshop text (TySh); text from an
        // importer is rotated with importedRotation above
        const QTransform tm = textTransform(text);
        if (hasTypeToolTransform(text) && (!qFuzzyIsNull(tm.m12()) || !qFuzzyIsNull(tm.m21())))
            reportUnsupported(textLayer, u"text transform"_s);
        const QList<qreal> trackings = runTrackings(text);
        for (qsizetype i = 0; i < runs.size(); ++i) {
            const auto &run = runs.at(i);
            if ((run.horizontalScale > 0 && !qFuzzyCompare(run.horizontalScale, 1.0))
                || (run.verticalScale > 0 && !qFuzzyCompare(run.verticalScale, 1.0)))
                reportUnsupported(textLayer, u"glyph scale"_s);
            if (!qFuzzyIsNull(run.baselineShift))
                reportUnsupported(textLayer, u"baseline shift"_s);
            // Tracking reaches the run's font (font.letterSpacing) only
            // when ligatures are off
            if (i < trackings.size() && !qFuzzyIsNull(trackings.at(i))
                && (run.font.letterSpacingType() != QFont::AbsoluteSpacing
                    || qFuzzyIsNull(run.font.letterSpacing())))
                reportUnsupported(textLayer, u"tracking"_s);
            if (run.listId >= 0 && !paragraphList)
                reportUnsupported(textLayer, u"list marker"_s);
        }
    }

    if (runs.size() == 1 && !paragraphList) {
        const auto run = runs.first();
        element->type = "Text";
        if (supportsFontFamily())
            element->properties.insert("renderType", "Text.NativeRendering"_L1);
        QRect rect = importedRotation ? rotatedBox.toRect() : computeTextBounds(text);
        qreal boxTopPadding = 0;
        if (photoshopBox) {
            const qreal leading = runLeading(run);
            const qreal ascent = boxTextAscent(run);
            // Photoshop adds the leadings up in single precision
            float y = float(firstBaselineOffset(run));
            for (qsizetype i = run.text.trimmed().isEmpty() ? 0 : leadingLineBreaks(run.text); i > 0; --i)
                y += float(leading);
            const qreal baseline = text->textFrame().top() + y;
            if (qFuzzyIsNull(leading - std::round(leading))) {
                rect = photoshopBoxRect(std::floor(baseline + 0.5) - std::round(ascent));
            } else {
                // Every line is rounded on its own: keep the fraction that
                // the whole pixels of the Text drop
                const qreal top = std::floor(baseline - ascent);
                rect = photoshopBoxRect(top);
                boxTopPadding = (baseline - ascent - top) * verticalScale;
            }
        }
        if (text->textType() == QPsdTextLayerItem::TextType::ParagraphText) {
            // WordWrap (not Wrap) so a label that just barely overflows the
            // Figma bbox under Qt's text engine doesn't break in the middle
            // of a word — it overflows visually, which is the right default
            // for short Latin labels (e.g. "EXT") and harmless for longer
            // paragraph text since wrapping still happens at word breaks.
            element->properties.insert("wrapMode"_L1, "Text.WordWrap"_L1);
        }

        if (!outputBase(textIndex, element, imports, rect))
            return false;
        element->properties.insert("text", formatText(run.text.trimmed().replace("\n", "\\n")));
        if (supportsFontFamily())
            element->properties.insert("font.family", u"\"%1\""_s.arg(run.font.family()));
        element->properties.insert("font.pixelSize", std::round(run.font.pointSizeF() * fontScaleFactor));
        {
            const int weight = run.font.weight();
            if (weight == QFont::Bold || run.fauxBold)
                element->properties.insert("font.bold", true);
            else if (weight != QFont::Normal && weight != 0)
                element->properties.insert("font.weight", weight);
        }
        if (run.font.italic() || run.fauxItalic)
            element->properties.insert("font.italic", true);
        if (run.underline)
            element->properties.insert("font.underline", true);
        if (run.strikethrough)
            element->properties.insert("font.strikeout", true);
        insertCaps(element->properties, run.font, run.fontCaps, run.text);
        if (run.font.letterSpacingType() == QFont::AbsoluteSpacing) {
            const qreal ls = run.font.letterSpacing();
            if (qAbs(ls) > 0.01)
                element->properties.insert("font.letterSpacing", ls * fontScaleFactor);
        } else if (run.font.letterSpacingType() == QFont::PercentageSpacing) {
            const qreal ls = run.font.letterSpacing();
            // Figma importer stores 100+value; Qt default is 0. Skip both "no change" cases.
            if (ls > 0.01 && qAbs(ls - 100.0) > 0.01)
                element->properties.insert("font.letterSpacing", ls - 100.0);
        }
        if (photoshopBox) {
            element->properties.insert("lineHeightMode", "Text.FixedHeight"_L1);
            element->properties.insert("lineHeight", exactNumber(runLeading(run) * fontScaleFactor));
            if (boxTopPadding > 0)
                element->properties.insert("topPadding", exactNumber(boxTopPadding));
        } else if (run.lineHeight > 0) {
            const qreal ratio = run.lineHeight / run.font.pointSizeF();
            element->properties.insert("lineHeight", ratio);
        }
        element->properties.insert("color", colorOrBinding(text, u"fill"_s, run.color, imports));
        element->properties.insert("horizontalAlignment",
            horizontalAlignmentString(run.alignment, {"Text.AlignLeft"_L1, "Text.AlignRight"_L1, "Text.AlignHCenter"_L1, "Text.AlignJustify"_L1}));
        if (photoshopBox) {
            // The vertical part of the alignment is a character setting of
            // Photoshop (StyleRunAlignment), not the alignment of the box
            element->properties.insert("verticalAlignment", "Text.AlignTop"_L1);
        } else {
            const auto vAlign = verticalAlignmentString(run.alignment, {"Text.AlignTop"_L1, "Text.AlignBottom"_L1, "Text.AlignVCenter"_L1});
            if (!vAlign.isEmpty())
                element->properties.insert("verticalAlignment", vAlign);
        }
        // No clip on Text — the Figma bbox is a layout hint, not a render
        // bound; clipping crops descenders when Qt's metrics differ slightly
        // from Figma's.
        finishImportedRotation(element);
    } else {
        element->type = "Item";
        QRect multiRect = importedRotation ? rotatedBox.toRect() : computeTextBounds(text);

        // The text of a run as it is laid out: the whitespace around the
        // whole text is trimmed, but not the spaces of a space-only run
        // between two runs, which are drawn
        auto laidOutText = [&](qsizetype r) {
            QString runText = runs.at(r).text;
            if (r == 0) {
                const qsizetype breaks = photoshopBox ? leadingLineBreaks(runText) : 0;
                qsizetype i = 0;
                while (i < runText.size() && runText.at(i).isSpace())
                    i++;
                runText.replace(0, i, QString(breaks, u'\n'));
            }
            if (r == runs.size() - 1) {
                qsizetype i = runText.size();
                while (i > 0 && runText.at(i - 1).isSpace())
                    i--;
                runText.truncate(i);
            }
            return runText;
        };

        // The rows of a Photoshop text box. A line's baseline is the leading
        // of that line, the largest of its runs (the line break counts as
        // part of the line it ends), below the one before, whatever the font
        // sizes of the two. So every row has its (first) baseline at the same
        // distance from its top, boxPivot, and is as high as the next line's
        // leading.
        QList<qreal> boxLeadings;
        QList<float> boxBaselines; // from the top of the box
        qreal boxPivot = 0;
        if (photoshopBox) {
            boxLeadings.append(0);
            qreal maxAscent = 0;
            const QPsdTextLayerItem::Run *firstRun = nullptr;
            for (qsizetype r = 0; r < runs.size(); ++r) {
                const auto &run = runs.at(r);
                const QStringList parts = laidOutText(r).split(u'\n');
                for (qsizetype i = 0; i < parts.size(); ++i) {
                    if (i > 0)
                        boxLeadings.append(0);
                    if (!parts.at(i).isEmpty() || i + 1 < parts.size())
                        boxLeadings.last() = std::max(boxLeadings.last(), runLeading(run));
                    if (!parts.at(i).isEmpty()) {
                        maxAscent = std::max(maxAscent, boxTextAscent(run));
                        if (!firstRun)
                            firstRun = &run;
                    }
                }
            }
            // Photoshop adds the leadings up in single precision
            boxBaselines.append(float(firstBaselineOffset(firstRun ? *firstRun : runs.first())));
            for (qsizetype i = 1; i < boxLeadings.size(); ++i)
                boxBaselines.append(boxBaselines.last() + float(boxLeadings.at(i)));
            const qreal baseline = text->textFrame().top() + boxBaselines.first();
            const qreal top = std::floor(baseline - maxAscent);
            boxPivot = baseline - top;
            multiRect = photoshopBoxRect(top);
        }
        if (!outputBase(textIndex, element, imports, multiRect))
            return false;
        finishImportedRotation(element);

        Element column;
        column.type = "Column";
        if (isParagraph) {
            column.properties.insert("anchors.fill", "parent");
        } else {
            column.properties.insert("anchors.centerIn", "parent");
        }

        imports->insert("QtQuick.Layouts");
        Element rowLayout;
        rowLayout.type = "RowLayout";
        rowLayout.properties.insert("spacing", 0);
        if (isParagraph) {
            rowLayout.properties.insert("width", "parent.width");
        } else {
            rowLayout.properties.insert("anchors.horizontalCenter", "parent.horizontalCenter");
        }

        // List items: every line of the item is indented to the text after
        // the marker (a hanging indent), and the marker is drawn on the
        // first line, as a child of the line's Text sitting on its first
        // baseline. `rowStart` tells whether the Text starts its line.
        auto addListMarker = [&](Element *textElement, const QPsdTextLayerItem::Run &run,
                                 bool rowStart, bool *markerPending) {
            if (!rowStart)
                return;
            const ListGeometry g = geometries.value(run.listId);
            if (g.textX > 0)
                textElement->properties.insert("Layout.leftMargin", g.textX * horizontalScale);
            if (!*markerPending)
                return;
            *markerPending = false;
            appendListMarker(textElement, run, (g.markerX - g.textX) * horizontalScale);
        };

        // Ends the current row. In a Photoshop text box its height is the
        // distance to the next line's baseline, plus its own leading for
        // every further line its text wraps to. It is set on the row, as a
        // RowLayout rounds its implicit height up to whole pixels; and it
        // counts the lines, as the implicit height of a Text whose leading is
        // smaller than its font's line height is more than its lines' leadings.
        qsizetype boxLine = 0;
        auto appendRow = [&]() {
            Element row = rowLayout;
            if (photoshopBox && boxLine + 1 < boxBaselines.size()) {
                const qreal advance = qreal(boxBaselines.at(boxLine + 1)) - boxBaselines.at(boxLine);
                QString height = exactNumber(advance * fontScaleFactor);
                if (!row.children.isEmpty()) {
                    QStringList lineCounts;
                    for (qsizetype i = 0; i < row.children.size(); ++i)
                        lineCounts.append(u"children[%1].lineCount"_s.arg(i));
                    const QString lineCount = lineCounts.size() == 1
                        ? lineCounts.first() : u"Math.max(%1)"_s.arg(lineCounts.join(u", "_s));
                    height = u"(%1 - 1) * %2 + %3"_s
                        .arg(lineCount, exactNumber(boxLeadings.at(boxLine) * fontScaleFactor), height);
                }
                row.properties.insert("height", height);
            }
            column.children.append(row);
            rowLayout.children.clear();
            ++boxLine;
        };

        for (qsizetype r = 0; r < runs.size(); ++r) {
            const auto &run = runs.at(r);
            const QString runText = laidOutText(r);
            if (runText.isEmpty())
                continue;
            const auto texts = runText.split("\n");
            bool first = true;
            // The marker belongs to the first line of the run: the run that
            // carries it starts its paragraph
            bool markerPending = paragraphList && !run.listMarker.isEmpty();
            for (const auto &text : texts) {
                if (first) {
                    first = false;
                } else {
                    markerPending = false;
                    appendRow();
                }
                if (text.isEmpty())
                    continue;
                Element textElement;
                textElement.type = "Text";
                if (supportsFontFamily())
                    textElement.properties.insert("renderType", "Text.NativeRendering"_L1);
                textElement.properties.insert("text", formatText(text));
                if (supportsFontFamily())
                    textElement.properties.insert("font.family", u"\"%1\""_s.arg(run.font.family()));
                textElement.properties.insert("font.pixelSize", std::round(run.font.pointSizeF() * fontScaleFactor));
                {
                    const int weight = run.font.weight();
                    if (weight != QFont::Normal && weight != 0)
                        textElement.properties.insert("font.weight", weight);
                }
                if (run.fauxBold)
                    textElement.properties.insert("font.bold", true);
                if (run.font.italic() || run.fauxItalic)
                    textElement.properties.insert("font.italic", true);
                if (run.underline)
                    textElement.properties.insert("font.underline", true);
                if (run.strikethrough)
                    textElement.properties.insert("font.strikeout", true);
                insertCaps(textElement.properties, run.font, run.fontCaps, text);
                if (run.font.letterSpacingType() == QFont::AbsoluteSpacing) {
                    const qreal ls = run.font.letterSpacing();
                    if (qAbs(ls) > 0.01)
                        textElement.properties.insert("font.letterSpacing", ls * fontScaleFactor);
                } else if (run.font.letterSpacingType() == QFont::PercentageSpacing) {
                    const qreal ls = run.font.letterSpacing();
                    if (ls > 0.01 && qAbs(ls - 100.0) > 0.01)
                        textElement.properties.insert("font.letterSpacing", ls - 100.0);
                }
                if (photoshopBox) {
                    textElement.properties.insert("lineHeightMode", "Text.FixedHeight"_L1);
                    textElement.properties.insert("lineHeight", exactNumber(boxLeadings.at(boxLine) * fontScaleFactor));
                } else if (run.lineHeight > 0) {
                    const qreal ratio = run.lineHeight / run.font.pointSizeF();
                    textElement.properties.insert("lineHeight", ratio);
                }
                textElement.properties.insert("color", colorOrBinding(textLayer, u"fill"_s, run.color, imports));
                if (photoshopBox) {
                    textElement.properties.insert("topPadding",
                        exactNumber((boxPivot - boxTextAscent(run)) * verticalScale));
                    textElement.properties.insert("Layout.alignment", "Qt.AlignTop"_L1);
                } else {
                    textElement.properties.insert("Layout.fillHeight", true);
                }
                if (isParagraph) {
                    textElement.properties.insert("Layout.fillWidth", true);
                    textElement.properties.insert("wrapMode"_L1, "Text.WordWrap"_L1);
                }
                textElement.properties.insert("horizontalAlignment",
                    horizontalAlignmentString(run.alignment, {"Text.AlignLeft"_L1, "Text.AlignRight"_L1, "Text.AlignHCenter"_L1, "Text.AlignJustify"_L1}));
                if (photoshopBox) {
                    textElement.properties.insert("verticalAlignment", "Text.AlignTop"_L1);
                } else {
                    const auto vAlign = verticalAlignmentString(run.alignment, {"Text.AlignTop"_L1, "Text.AlignBottom"_L1, "Text.AlignVCenter"_L1});
                    if (!vAlign.isEmpty())
                        textElement.properties.insert("verticalAlignment", vAlign);
                }
                if (paragraphList && run.listId >= 0)
                    addListMarker(&textElement, run, rowLayout.children.isEmpty(), &markerPending);
                rowLayout.children.append(textElement);
            }
        }
        appendRow();
        element->children.append(column);
    }
    return true;
}

namespace {
// Inner shadow (IrSh) and outer glow (OrGl) of a layer, decoded as QPsdView
// does (src/psdwidget/qpsdabstractitem.cpp). applyInnerShadows() draws the
// inner shadow, appendWithOuterGlow() the outer glow.
struct ShadowGlowEffect
{
    enum Kind { InnerShadow, OuterGlow };
    Kind kind = InnerShadow;
    QColor color = Qt::black;
    QPsdBlend::Mode blendMode = QPsdBlend::Mode::Multiply;
    qreal opacity = 1.0;
    qreal angle = 120.0;    // light angle, counter-clockwise from +x
    qreal distance = 0.0;
    qreal size = 0.0;
    qreal spread = 0.0;     // spread / choke, 0-1
    qreal range = 1.0;      // glow contour range, 0-1
    bool useGlobalLight = false;
    bool noise = false;         // has a noise the export does not draw
    bool linearContour = true;
    // Outer glow only
    bool gradient = false;      // coloured by a gradient instead of a colour
    bool precise = false;       // technique Precise instead of Softer
};

qreal fxUnitValue(const QHash<QByteArray, QVariant> &data, const QByteArray &key, qreal defaultValue = 0.0)
{
    const auto it = data.constFind(key);
    if (it == data.constEnd())
        return defaultValue;
    if (it->metaType() == QMetaType::fromType<QPsdUnitFloat>())
        return it->value<QPsdUnitFloat>().value();
    bool ok = false;
    const qreal v = it->toDouble(&ok);
    return ok ? v : defaultValue;
}

QPsdBlend::Mode fxBlendMode(const QHash<QByteArray, QVariant> &data, QPsdBlend::Mode defaultMode)
{
    const auto it = data.constFind("Md  ");
    if (it == data.constEnd() || it->metaType() != QMetaType::fromType<QPsdEnum>())
        return defaultMode;
    const auto mode = it->value<QPsdEnum>().value();
    return mode.isEmpty() ? defaultMode : QPsdBlend::from(mode);
}

// Effect parameters come from an untrusted file and size the buffers:
// clamp them to Photoshop's ranges
qreal fxBounded(qreal v, qreal lo, qreal hi, qreal fallback)
{
    return qIsFinite(v) ? qBound(lo, v, hi) : fallback;
}

void sanitizeShadowGlow(ShadowGlowEffect &e)
{
    const ShadowGlowEffect defaults;
    e.opacity = fxBounded(e.opacity, 0.0, 1.0, defaults.opacity);
    e.angle = qIsFinite(e.angle) ? std::fmod(e.angle, 360.0) : defaults.angle;
    e.distance = fxBounded(e.distance, 0.0, 1000.0, defaults.distance);
    e.size = fxBounded(e.size, 0.0, 250.0, defaults.size);
    e.spread = fxBounded(e.spread, 0.0, 1.0, defaults.spread);
    e.range = fxBounded(e.range, 0.01, 1.0, defaults.range);
}

// The enabled inner shadows and outer glows of `item`, from the lmfx / lfx2
// descriptors, else from the legacy lrFX block. An inner shadow in neither is
// taken from innerShadow(). Effects using the global light take `globalAngle`.
QList<ShadowGlowEffect> shadowGlowEffects(const QPsdAbstractLayerItem *item, qreal globalAngle)
{
    QList<ShadowGlowEffect> effects;
    if (!item)
        return effects;
    const auto ali = item->record().additionalLayerInformation();
    QByteArray key;
    for (const char *candidate : {"lmfx", "lfx2", "lfxs"}) {
        if (ali.contains(candidate) && ali.value(candidate).canConvert<QPsdDescriptor>()) {
            key = candidate;
            break;
        }
    }
    if (!key.isEmpty()) {
        const auto fx = ali.value(key).value<QPsdDescriptor>().data();
        if (!fx.value("masterFXSwitch", true).toBool())
            return effects;
        const struct {
            ShadowGlowEffect::Kind kind;
            QByteArray single;
            QByteArray multi;
        } kinds[] = {
            { ShadowGlowEffect::InnerShadow, "IrSh", "innerShadowMulti" },
            { ShadowGlowEffect::OuterGlow, "OrGl", "" },
        };
        for (const auto &k : kinds) {
            QVariantList entries;
            if (!k.multi.isEmpty() && fx.contains(k.multi))
                entries = fx.value(k.multi).toList();
            else if (fx.contains(k.single))
                entries.append(fx.value(k.single));
            for (const auto &entry : entries) {
                if (!entry.canConvert<QPsdDescriptor>())
                    continue;
                const auto data = entry.value<QPsdDescriptor>().data();
                if (!data.value("enab", true).toBool())
                    continue;
                const bool glow = k.kind == ShadowGlowEffect::OuterGlow;
                ShadowGlowEffect e;
                e.kind = k.kind;
                e.opacity = fxUnitValue(data, "Opct", 100.0) / 100.0;
                e.size = fxUnitValue(data, "blur");
                e.angle = fxUnitValue(data, "lagl", 120.0);
                e.useGlobalLight = data.value("uglg", false).toBool();
                const QColor color = QtPsdGui::descriptorColor(data.value("Clr "));
                e.color = color.isValid() ? color : (glow ? QColor(255, 255, 190) : QColor(Qt::black));
                e.blendMode = fxBlendMode(data, glow ? QPsdBlend::Mode::Screen : QPsdBlend::Mode::Multiply);
                e.distance = fxUnitValue(data, "Dstn");
                // Spread / choke is a percentage of the size
                e.spread = fxUnitValue(data, "Ckmt") / 100.0;
                if (glow) {
                    e.range = fxUnitValue(data, "Inpr", 50.0) / 100.0;
                    e.gradient = !data.contains("Clr ") && data.contains("Grad");
                    e.precise = data.value("GlwT").value<QPsdEnum>().value() == "PrBL";
                }
                e.noise = fxUnitValue(data, "Nose") > 0.0;
                e.linearContour = contourIsLinear(data, "TrnS");
                effects.append(e);
            }
        }
    } else {
        // Legacy effects block (Photoshop 5): integers, or 16.16 fixed point
        auto legacy = [](qint64 v) { return qAbs(v) > 0xFFFF ? v / 65536.0 : qreal(v); };
        for (const auto &effect : item->effects()) {
            if (effect.metaType() == QMetaType::fromType<QPsdShadowEffect>()) {
                const auto shadow = effect.value<QPsdShadowEffect>();
                if (shadow.type() != QPsdAbstractEffect::InnerShadow)
                    continue;
                ShadowGlowEffect e;
                e.color = QColor(shadow.nativeColor());
                e.blendMode = shadow.blendMode();
                e.opacity = shadow.opacity();
                e.angle = legacy(qint32(shadow.angle()));
                e.distance = legacy(qint32(shadow.distance()));
                e.size = legacy(qint32(shadow.blur()));
                e.useGlobalLight = shadow.useAngleInAllEffects();
                effects.append(e);
            } else if (effect.metaType() == QMetaType::fromType<QPsdOglwEffect>()) {
                const auto glow = effect.value<QPsdOglwEffect>();
                ShadowGlowEffect e;
                e.kind = ShadowGlowEffect::OuterGlow;
                e.color = QColor(glow.nativeColor());
                e.blendMode = glow.blendMode();
                e.opacity = glow.opacity();
                e.size = legacy(qint32(glow.blur()));
                effects.append(e);
            }
        }
    }
    // An inner shadow set with setInnerShadow() (the Figma importer does; a
    // PSD has the descriptors above). Its angle is the direction the shadow
    // moves in, clockwise from +x, not where the light comes from.
    const QCborMap plain = item->innerShadow();
    if (!plain.isEmpty() && std::none_of(effects.cbegin(), effects.cend(), [](const ShadowGlowEffect &e) {
            return e.kind == ShadowGlowEffect::InnerShadow; })) {
        ShadowGlowEffect e;
        const QColor color(plain.value("color"_L1).toString());
        if (color.isValid())
            e.color = color;
        e.blendMode = QPsdBlend::Normal;
        e.opacity = plain.value("opacity"_L1).toDouble(1.0);
        e.angle = 180.0 - plain.value("angle"_L1).toDouble();
        e.distance = plain.value("distance"_L1).toDouble();
        e.size = plain.value("size"_L1).toDouble();
        effects.append(e);
    }
    for (auto &e : effects) {
        if (e.useGlobalLight)
            e.angle = globalAngle;
        sanitizeShadowGlow(e);
    }
    return effects;
}

bool hasShadowGlow(const QList<ShadowGlowEffect> &effects, ShadowGlowEffect::Kind kind)
{
    return std::any_of(effects.cbegin(), effects.cend(), [kind](const ShadowGlowEffect &e) {
        return e.kind == kind && e.opacity > 0.0;
    });
}

} // namespace

namespace {
// The enabled IrGl descriptor of the layer's lmfx / lfx2 effects (what
// QPsdAbstractLayerItem::innerGlow() was decoded from); empty when the layer
// has none or the effects are switched off
QHash<QByteArray, QVariant> innerGlowDescriptor(const QPsdAbstractLayerItem *item)
{
    const auto ali = item->record().additionalLayerInformation();
    for (const char *key : { "lmfx", "lfx2" }) {
        if (!ali.contains(key) || !ali.value(key).canConvert<QPsdDescriptor>())
            continue;
        const auto fx = ali.value(key).value<QPsdDescriptor>().data();
        if (!fx.value("masterFXSwitch", true).toBool() || !fx.value("IrGl").canConvert<QPsdDescriptor>())
            return {};
        const auto glow = fx.value("IrGl").value<QPsdDescriptor>().data();
        return glow.value("enab", false).toBool() ? glow : QHash<QByteArray, QVariant>();
    }
    return {};
}

// Index of a blend mode in blend.frag / innerglow.frag; -1 for Normal
int innerGlowBlendIndex(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::Multiply:     return 0;
    case QPsdBlend::Screen:       return 1;
    case QPsdBlend::Overlay:      return 2;
    case QPsdBlend::Darken:       return 3;
    case QPsdBlend::Lighten:      return 4;
    case QPsdBlend::ColorDodge:   return 5;
    case QPsdBlend::ColorBurn:    return 6;
    case QPsdBlend::HardLight:    return 7;
    case QPsdBlend::SoftLight:    return 8;
    case QPsdBlend::Difference:   return 9;
    case QPsdBlend::Exclusion:    return 10;
    case QPsdBlend::LinearBurn:   return 11;
    case QPsdBlend::LinearDodge:  return 12;
    case QPsdBlend::VividLight:   return 13;
    case QPsdBlend::LinearLight:  return 14;
    case QPsdBlend::PinLight:     return 15;
    case QPsdBlend::HardMix:      return 16;
    case QPsdBlend::Subtract:     return 17;
    case QPsdBlend::Divide:       return 18;
    case QPsdBlend::DarkerColor:  return 19;
    case QPsdBlend::LighterColor: return 20;
    case QPsdBlend::Hue:          return 21;
    case QPsdBlend::Saturation:   return 22;
    case QPsdBlend::Color:        return 23;
    case QPsdBlend::Luminosity:   return 24;
    default:                      return -1;
    }
}
} // namespace

bool QPsdQmlExporterPlugin::drawsInnerGlowNatively(const QPsdAbstractLayerItem *item) const
{
    return item && effectMode() != NoGPU && !item->innerGlow().isEmpty();
}

// Inner Glow (IrGl) as two ShaderEffect passes of innerglow.frag.qsb with
// QPsdView's intensity profiles (QtPsdGui::innerGlowField in
// src/psdgui/qpsdeffectraster.cpp; the centre-source profile was fitted
// against the Photoshop composite of psd-zoo effect/inner_glow_center.psd).
// The final pass is the first layer.effect of the element: it reads the
// layer texture, blends the glow colour into it with the effect's blend mode
// at intensity * opacity * layer alpha, and keeps the layer's coverage. A
// hidden child pass runs the horizontal half of the separable profile into a
// float ShaderEffectSource. Nothing is baked. Glow parameters without a
// native counterpart are reported as left out: noise, a contour other than
// linear, a range other than the one the profile was checked at, jitter,
// the technique Precise, choke of a centre-source glow and the Dissolve
// blend mode. The software scene graph runs no
// ShaderEffect; the layer.effect is disabled there (the layer shows without
// its glow).
void QPsdQmlExporterPlugin::applyInnerGlow(const QPsdAbstractLayerItem *item, Element *element) const
{
    if (!drawsInnerGlowNatively(item))
        return;
    const QCborMap glow = item->innerGlow();
    const bool center = glow.value("center"_L1).toBool();
    const qreal size = fxBounded(glow.value("size"_L1).toDouble(), 0.0, 250.0, 0.0);
    const qreal choke = fxBounded(glow.value("choke"_L1).toDouble() / 100.0, 0.0, 1.0, 0.0);
    const qreal opacity = fxBounded(glow.value("opacity"_L1).toDouble(1.0), 0.0, 1.0, 1.0);
    QColor color(glow.value("color"_L1).toString());
    if (!color.isValid())
        color = QColor(255, 255, 190);
    QPsdBlend::Mode mode = QPsdBlend::from(glow.value("mode"_L1).toString().toLatin1());
    if (mode == QPsdBlend::Dissolve) {
        reportUnsupported(item, u"inner glow blend mode Dissolve"_s);
        mode = QPsdBlend::Normal;
    }

    const auto raw = innerGlowDescriptor(item);
    if (fxUnitValue(raw, "Nose") > 0.0)
        reportUnsupported(item, u"inner glow noise"_s);
    if (fxUnitValue(raw, "ShdN") > 0.0)
        reportUnsupported(item, u"inner glow jitter"_s);
    // The profiles reproduce Photoshop at the range of the psd-zoo files
    // they were checked on: 100 % for the centre source
    // (inner_glow_center.psd), 50 % for the edge source (inner_glow.psd);
    // both use the technique Softer
    const qreal checkedRange = center ? 100.0 : 50.0;
    if (qAbs(fxUnitValue(raw, "Inpr", checkedRange) - checkedRange) > 0.5)
        reportUnsupported(item, u"inner glow range"_s);
    if (raw.value("GlwT").canConvert<QPsdEnum>() && raw.value("GlwT").value<QPsdEnum>().value() == "PrBL")
        reportUnsupported(item, u"inner glow technique Precise"_s);
    if (raw.contains("TrnS") && raw.value("TrnS").canConvert<QPsdDescriptor>()) {
        const auto contour = raw.value("TrnS").value<QPsdDescriptor>().data();
        const QString name = contour.value("Nm  ").toString();
        if (!name.isEmpty() && name != "Linear"_L1 && name != "$$$/Contours/Defaults/Linear=Linear"_L1)
            reportUnsupported(item, u"inner glow contour"_s);
    }
    if (center && choke > 0.0)
        reportUnsupported(item, u"inner glow choke"_s);

    const int n = m_innerGlowCounter++;
    const auto addUniforms = [&](Element *effect, int pass) {
        effect->properties.insert("fragmentShader", u"\"innerglow.frag.qsb\""_s);
        effect->properties.insert("property int igPass", pass);
        effect->properties.insert("property real center", center ? 1.0 : 0.0);
        // Distances are in texels of the layer texture, one per item pixel
        effect->properties.insert("property real size", size * unitScale);
        effect->properties.insert("property real choke", center ? 0.0 : choke);
        effect->properties.insert("property real texW", u"width"_s);
        effect->properties.insert("property real texH", u"height"_s);
        effect->properties.insert("property color glowColor", u"\"%1\""_s.arg(color.name(QColor::HexRgb)));
        effect->properties.insert("property real glowOpacity", opacity);
        effect->properties.insert("property int blendMode", innerGlowBlendIndex(mode));
    };

    // Horizontal pass, rendered into a float texture of the layer's size
    Element pass;
    pass.type = "ShaderEffect";
    pass.id = u"_ig_%1_h"_s.arg(n);
    pass.properties.insert("anchors.fill", "parent");
    pass.properties.insert("blending", false);
    pass.properties.insert("property var source", u"parent.source"_s);
    pass.properties.insert("property var image", u"parent.source"_s);
    addUniforms(&pass, 0);
    Element texture;
    texture.type = "ShaderEffectSource";
    texture.id = pass.id + "_tex"_L1;
    texture.properties.insert("anchors.fill", "parent");
    texture.properties.insert("sourceItem", pass.id);
    texture.properties.insert("hideSource", true);
    texture.properties.insert("visible", false);
    texture.properties.insert("format", u"ShaderEffectSource.RGBA32F"_s);
    texture.properties.insert("textureSize", u"Qt.size(width, height)"_s);

    // Vertical pass and composite: the layer with its glow
    Element effect;
    effect.type = "ShaderEffect";
    effect.properties.insert("property var source", u"null"_s);
    effect.properties.insert("property var image", texture.id);
    addUniforms(&effect, 1);
    effect.children.append(pass);
    effect.children.append(texture);
    element->layers.prepend(effect);
    // No ShaderEffect on the software scene graph: show the layer as is
    element->properties.insert("layer.enabled", innerGlowLayerEnabled);
    m_needsInnerGlowShader = true;
}

// Inner Shadow (IrSh) as ShaderEffect passes of innershadow.frag.qsb with
// QPsdView's maths (QPsdAbstractItem::applyEffectsInside(); its softening was
// fitted to the Photoshop composites of psd-zoo effect/inner_shadow.psd and
// combined_3.psd): the inverted layer alpha, grown by the choke, moved away
// from the light by whole pixels and softened by a box of the remaining
// size applied twice, tinted and blended into the layer with the effect's
// blend mode and opacity, within the layer's coverage. Each shadow is one
// layer.effect whose hidden child passes render into float
// ShaderEffectSource textures. Nothing is baked. Noise, a contour other than
// linear and the Dissolve blend mode are not drawn and are reported. As for
// the inner glow, the layer.effect is off on the software scene graph.
void QPsdQmlExporterPlugin::applyInnerShadows(const QPsdAbstractLayerItem *item, Element *element, ImportData *imports) const
{
    if (!item || effectMode() == NoGPU)
        return;
    const auto *guiModel = model()->guiLayerTreeItemModel();
    const auto effects = shadowGlowEffects(item, guiModel ? guiModel->globalLightAngle() : 120.0);
    // The descriptor lists the topmost shadow first: draw from the last
    for (auto it = effects.crbegin(); it != effects.crend(); ++it) {
        const ShadowGlowEffect &e = *it;
        if (e.kind != ShadowGlowEffect::InnerShadow || e.opacity <= 0.0)
            continue;
        if (e.blendMode == QPsdBlend::Dissolve)
            reportUnsupported(item, u"inner shadow blend mode Dissolve"_s);
        if (e.noise)
            reportUnsupported(item, u"inner shadow noise"_s);
        if (!e.linearContour)
            reportUnsupported(item, u"inner shadow contour"_s);

        // The shadow falls away from the light and Photoshop moves it by
        // whole pixels, a half away from zero. cos(120 deg) is a hair short
        // of one half in floating point: the grain takes that error out.
        const auto wholePixels = [](qreal v) {
            constexpr qreal grain = 1048576.0;
            return qRound(std::round(v * grain) / grain);
        };
        const qreal rad = qDegreesToRadians(e.angle);
        const int dx = qRound(wholePixels(-qCos(rad) * e.distance) * horizontalScale);
        const int dy = qRound(wholePixels(qSin(rad) * e.distance) * verticalScale);
        const qreal choke = e.size * e.spread * unitScale;
        const qreal blur = e.size * (1.0 - e.spread) * unitScale;

        // (a Figma variable may be bound to the colour)
        const QString color = item->variableBindings().value(u"innerShadow.color"_s).isEmpty()
            ? u"\"%1\""_s.arg(e.color.name(QColor::HexRgb))
            : colorOrBinding(item, u"innerShadow.color"_s, e.color, imports);

        const QString prefix = u"_is_%1"_s.arg(m_innerShadowCounter++);
        const auto addPass = [&](Element *effect, int pass, const QString &image) {
            effect->type = "ShaderEffect";
            effect->properties.insert("fragmentShader", u"\"innershadow.frag.qsb\""_s);
            effect->properties.insert("property var image", image);
            effect->properties.insert("property int isPass", pass);
            // Distances are in texels of the layer texture, one per item pixel
            effect->properties.insert("property real choke", choke);
            effect->properties.insert("property real blur", blur);
            effect->properties.insert("property real texW", u"width"_s);
            effect->properties.insert("property real texH", u"height"_s);
            effect->properties.insert("property vector2d offset", u"Qt.vector2d(%1, %2)"_s.arg(dx).arg(dy));
            effect->properties.insert("property color shadowColor", color);
            effect->properties.insert("property real shadowOpacity", e.opacity);
            effect->properties.insert("property int blendMode", innerGlowBlendIndex(e.blendMode));
        };

        Element effect;
        QString image = u"parent.source"_s;
        // Passes 0 and 1 grow the shadow by the choke
        for (int pass = choke > 0.0 ? 0 : 2; pass < 3; ++pass) {
            Element shader;
            shader.id = u"%1_p%2"_s.arg(prefix).arg(pass);
            addPass(&shader, pass, image);
            shader.properties.insert("anchors.fill", "parent");
            shader.properties.insert("blending", false);
            shader.properties.insert("property var source", u"parent.source"_s);
            Element texture;
            texture.type = "ShaderEffectSource";
            texture.id = shader.id + "_tex"_L1;
            texture.properties.insert("anchors.fill", "parent");
            texture.properties.insert("sourceItem", shader.id);
            texture.properties.insert("hideSource", true);
            texture.properties.insert("visible", false);
            texture.properties.insert("format", u"ShaderEffectSource.RGBA32F"_s);
            texture.properties.insert("textureSize", u"Qt.size(width, height)"_s);
            effect.children.append(shader);
            effect.children.append(texture);
            image = texture.id;
        }
        addPass(&effect, 3, image);
        effect.properties.insert("property var source", u"null"_s);
        element->layers.append(effect);
        // No ShaderEffect on the software scene graph: show the layer as is
        element->properties.insert("layer.enabled", innerGlowLayerEnabled);
        m_needsInnerShadowShader = true;
    }
}

void QPsdQmlExporterPlugin::reportOuterGlow(const QPsdAbstractLayerItem *item) const
{
    // (reportUnsupportedEffects() does in NoGPU)
    if (effectMode() != NoGPU && hasShadowGlow(shadowGlowEffects(item, 120.0), ShadowGlowEffect::OuterGlow))
        reportUnsupported(item, u"outer glow effect"_s);
}

// Outer Glow (OrGl) as ShaderEffect passes of outerglow.frag.qsb with
// QPsdView's maths (QPsdAbstractItem::paintEffectsBehind()): the layer alpha
// grown by the spread, softened by a box as wide as the rest of the size
// applied twice (QPsdView takes a Gaussian, which is further from Photoshop:
// see the shader), divided by the contour range and tinted. Photoshop stacks drop shadow, glow
// and layer, and the glow blends with everything below the layer, so this
// cannot be a layer.effect of the layer. `parent` gets, bottom up:
//   - the drop shadow of the layer, taken from its layer.effect and drawn by
//     the same shader (when it has one),
//   - the glow, which carries its blend mode for applyBlendModes(),
//   - the layer, in an Item that fills the parent: the passes read its
//     coverage from there, with its masks and transform applied and without
//     its opacity, which fades the layer, the glow and the shadow.
// The fill opacity fades the layer's pixels only: a glow drawn here takes the
// layer opacity and the coverage before that fade.
// Nothing is baked. Not drawn and reported: the whole glow when its blend
// mode has no shader counterpart (Dissolve), it is coloured by a gradient, or
// the coverage is lost (fillFadedInImage below);
// else noise, a contour other than linear and the technique Precise. On the
// software scene graph no ShaderEffect runs: the layer shows without its glow.
void QPsdQmlExporterPlugin::appendWithOuterGlow(const QPsdAbstractLayerItem *item, Element element,
                                                bool drawable, bool textInMaskItem, Element *parent) const
{
    const auto effects = effectMode() == NoGPU ? QList<ShadowGlowEffect>() : shadowGlowEffects(item, 120.0);
    const auto it = std::find_if(effects.cbegin(), effects.cend(), [](const ShadowGlowEffect &e) {
        return e.kind == ShadowGlowEffect::OuterGlow && e.opacity > 0.0;
    });
    if (it == effects.cend()) {
        parent->children.append(element);
        return;
    }
    const ShadowGlowEffect &glow = *it;
    const int blendIndex = innerGlowBlendIndex(glow.blendMode);
    // saveLayerImage() multiplies the fill opacity into the picture of an image
    // layer that has a drop shadow, a stroke or an entry in effects(). The
    // coverage the glow follows cannot be read back from that alpha.
    const bool fillFadedInImage = item->type() == QPsdAbstractLayerItem::Image && item->fillOpacity() < 1.0
        && (!item->dropShadow().isEmpty() || !item->effects().isEmpty() || item->border());
    // With "Transparency Shapes Layer" off the effect shape is the full
    // canvas, which leaves no room for a glow
    if (!drawable || fillFadedInImage || element.type.trimmed().isEmpty() || glow.gradient || !item->transparencyShapesLayer()
        || (blendIndex < 0 && glow.blendMode != QPsdBlend::Normal)) {
        reportUnsupported(item, u"outer glow effect"_s);
        parent->children.append(element);
        return;
    }
    if (glow.noise)
        reportUnsupported(item, u"outer glow noise"_s);
    if (!glow.linearContour)
        reportUnsupported(item, u"outer glow contour"_s);
    if (glow.precise)
        reportUnsupported(item, u"outer glow technique Precise"_s);

    const QString prefix = u"_og_%1"_s.arg(m_outerGlowCounter);
    if (element.id.isEmpty())
        element.id = prefix + "_layer"_L1;

    Element layer;
    layer.type = "Item";
    layer.id = prefix;
    layer.properties.insert("anchors.fill", "parent");
    for (const QString &key : { u"opacity"_s, u"property string blendMode"_s }) {
        if (element.properties.contains(key))
            layer.properties.insert(key, element.properties.take(key));
    }
    // The layer that composites the element for its opacity goes with it
    if (isCompositedOnly(element) && layer.properties.contains("opacity"_L1))
        layer.properties.insert("layer.enabled"_L1, element.properties.take("layer.enabled"_L1));
    // A text in the Item of its raster mask has the opacity itself
    if (textInMaskItem && element.children.last().properties.contains(u"opacity"_s))
        layer.properties.insert(u"opacity"_s, element.children.last().properties.take(u"opacity"_s));
    // The element in a touch area repeats the opacity of the touch area; left
    // there it would fade the coverage
    if (element.type == "MouseArea"_L1 && !element.children.isEmpty())
        element.children.last().properties.remove(u"opacity"_s);
    // The opacity of the layer's element may include the fill opacity
    // (displayOpacity()), which the effects do not take
    const QVariant effectsOpacity = item->fillOpacity() < 1.0
        ? QVariant(item->opacity()) : QVariant(u"%1.opacity"_s.arg(prefix));

    // The part of the parent the effects cover: the layer's box, or all of
    // the parent for text, whose glyphs may be rotated and wider than the
    // item's box, and the reach of the effects around it
    qreal strokes = 0;
    for (const QPsdBorder *b : item->borders()) {
        if (b && b->isEnable())
            strokes = std::max<qreal>(strokes, b->size());
    }
    const QString box = item->type() == QPsdAbstractLayerItem::Text ? prefix : element.id;
    const QString origin = box == prefix ? u"0"_s : box + u".%1"_s;
    const auto addEffect = [&](const QString &id, qreal reach, const QVariantHash &uniforms, bool grown) {
        const int margin = qCeil((reach + strokes) * unitScale) + 2;
        const auto start = [&](QLatin1StringView axis) {
            return u"Math.floor(%1) - %2"_s.arg(origin.contains(u'%') ? origin.arg(axis) : origin).arg(margin);
        };
        const auto extent = [&](QLatin1StringView axis) {
            return u"Math.ceil(%1.%2) + %3"_s.arg(box, axis).arg(2 * margin + 1);
        };
        Element area;
        area.type = "Item";
        area.id = id + "_area"_L1;
        area.properties.insert("x", start("x"_L1));
        area.properties.insert("y", start("y"_L1));
        area.properties.insert("width", extent("width"_L1));
        area.properties.insert("height", extent("height"_L1));

        const auto addTexture = [&](const QString &sourceItem) {
            Element texture;
            texture.type = "ShaderEffectSource";
            texture.id = sourceItem + "_tex"_L1;
            texture.properties.insert("anchors.fill", "parent");
            texture.properties.insert("sourceItem", sourceItem);
            texture.properties.insert("visible", false);
            texture.properties.insert("textureSize", u"Qt.size(width, height)"_s);
            return texture;
        };
        Element coverage = addTexture(prefix);
        coverage.id = id + "_src"_L1;
        coverage.properties.insert("sourceRect", u"Qt.rect(%1.x, %1.y, width, height)"_s.arg(area.id));
        area.children.append(coverage);

        QString image = coverage.id;
        // Passes 0 and 1 grow the coverage by the spread
        for (int pass = grown ? 0 : 2; pass <= 3; ++pass) {
            Element shader;
            shader.type = "ShaderEffect";
            shader.id = u"%1_p%2"_s.arg(id).arg(pass);
            shader.properties = uniforms;
            shader.properties.insert("anchors.fill", "parent");
            shader.properties.insert("fragmentShader", u"\"outerglow.frag.qsb\""_s);
            shader.properties.insert("property var source", coverage.id);
            shader.properties.insert("property var image", image);
            shader.properties.insert("property int ogPass", pass);
            // Distances are in texels, one per item pixel
            shader.properties.insert("property real texW", u"width"_s);
            shader.properties.insert("property real texH", u"height"_s);
            shader.properties.insert("property real contentOpacity", u"%1.opacity"_s.arg(prefix));
            if (pass < 3)
                shader.properties.insert("blending", false);
            area.children.append(shader);
            if (pass < 3) {
                Element texture = addTexture(shader.id);
                texture.properties.insert("hideSource", true);
                texture.properties.insert("format", u"ShaderEffectSource.RGBA32F"_s);
                area.children.append(texture);
                image = texture.id;
            }
        }

        Element effect;
        effect.type = "Item";
        effect.id = id;
        effect.properties.insert("anchors.fill", "parent");
        effect.properties.insert("opacity", effectsOpacity);
        effect.children.append(area);
        return effect;
    };

    // The drop shadow outputBase() gave the layer. (A touch area and the
    // Item of a text's raster mask hold the layer's element as their last
    // child.)
    Element *shadowed = textInMaskItem || (element.type == "MouseArea"_L1 && !element.children.isEmpty())
        ? &element.children.last() : &element;
    const auto isDropShadow = [](const Element &e) {
        return e.properties.contains("shadowEnabled"_L1) || e.type == "GE.DropShadow"_L1;
    };
    const auto shadow = parseDropShadow(item->dropShadow());
    if (shadow && shadowed->layers.removeIf(isDropShadow) > 0) {
        if (shadowed->layers.isEmpty() && hasSoftwareGuard(*shadowed))
            shadowed->properties.remove("layer.enabled"_L1);
        const QCborMap map = item->dropShadow();
        qreal angle = qRadiansToDegrees(shadow->angleRad);
        if (map.value("useGlobalLight"_L1).toBool()) {
            if (const auto *guiModel = model()->guiLayerTreeItemModel())
                angle = guiModel->globalLightAngle();
        }
        ShadowGlowEffect s;
        s.angle = angle;
        s.distance = shadow->distance;
        s.size = shadow->blur;
        s.spread = shadow->spread;
        sanitizeShadowGlow(s);
        // Photoshop moves a shadow by whole pixels, a half away from zero;
        // the grain takes the error of the trigonometry out
        const auto wholePixels = [](qreal v) {
            constexpr qreal grain = 1048576.0;
            return qRound(std::round(v * grain) / grain);
        };
        const qreal rad = qDegreesToRadians(s.angle);
        const int dx = qRound(wholePixels(-qCos(rad) * s.distance) * horizontalScale);
        const int dy = qRound(wholePixels(qSin(rad) * s.distance) * verticalScale);
        parent->children.append(addEffect(prefix + "_shadow"_L1, s.size + s.distance, {
            { u"property real spread"_s, s.size * s.spread * unitScale },
            { u"property real blur"_s, s.size * (1.0 - s.spread) * unitScale },
            { u"property vector2d offset"_s, u"Qt.vector2d(%1, %2)"_s.arg(dx).arg(dy) },
            { u"property real range"_s, 1.0 },
            { u"property real knockout"_s, map.value("layerConceals"_L1).toBool(true) ? 1.0 : 0.0 },
            // The opacity is in the colour's alpha
            { u"property color effectColor"_s, colorOrBinding(item, u"dropShadow.color"_s, shadow->color) },
            { u"property real effectOpacity"_s, 1.0 },
        }, s.size * s.spread > 0.0));
    }

    Element glowElement = addEffect(outerGlowPrefix + QString::number(m_outerGlowCounter), glow.size, {
        { u"property real spread"_s, glow.size * glow.spread * unitScale },
        { u"property real blur"_s, glow.size * (1.0 - glow.spread) * unitScale },
        { u"property vector2d offset"_s, u"Qt.vector2d(0, 0)"_s },
        { u"property real range"_s, glow.range },
        { u"property real knockout"_s, 1.0 },
        { u"property color effectColor"_s, u"\"%1\""_s.arg(glow.color.name(QColor::HexRgb)) },
        { u"property real effectOpacity"_s, glow.opacity },
    }, glow.size * glow.spread > 0.0);
    if (blendIndex >= 0) {
        glowElement.properties.insert("property string blendMode",
                                      u"\"%1\""_s.arg(blendModeString(glow.blendMode)));
        m_outerGlowBlends.insert(glowElement.id, { item, blendIndex });
    }
    parent->children.append(glowElement);
    layer.children.append(element);
    parent->children.append(layer);
    ++m_outerGlowCounter;
    m_needsOuterGlowShader = true;
}

void QPsdQmlExporterPlugin::resolveOuterGlows(const QModelIndex &folder, Element *element, ImportData *imports) const
{
    const auto isBlendedGlow = [](const Element &child) {
        return child.id.startsWith(outerGlowPrefix) && child.properties.contains("property string blendMode"_L1);
    };
    if (std::none_of(element->children.cbegin(), element->children.cend(), isBlendedGlow))
        return;

    const auto *folderItem = folder.isValid()
        ? dynamic_cast<const QPsdFolderLayerItem *>(model()->layerItem(folder)) : nullptr;
    if (folderItem && !folderItem->artboardRect().isValid() && isPassThroughFolder(folderItem)) {
        // The backdrop is what lies below the group, out of reach here
        element->children.removeIf([&](const Element &child) {
            if (!isBlendedGlow(child))
                return false;
            reportUnsupported(m_outerGlowBlends.value(child.id).item, u"outer glow effect"_s);
            return true;
        });
        return;
    }
    applyBlendModes(element, imports);
}

// Everything below the glow, and the glow, as the two sources of blend.frag.
// On the software scene graph, which runs no ShaderEffect, what is below
// stays visible as it is.
void QPsdQmlExporterPlugin::blendOuterGlow(const Element &glow, QList<Element> *accumulated) const
{
    const QString n = glow.id.mid(outerGlowPrefix.size());
    Element foregroundGlow = glow;
    foregroundGlow.properties.remove("property string blendMode"_L1);

    Element background;
    background.type = "Item";
    background.id = u"_glow_bg_%1"_s.arg(n);
    background.properties.insert("anchors.fill", "parent");
    background.properties.insert("layer.enabled", innerGlowLayerEnabled);
    background.properties.insert("opacity", u"GraphicsInfo.api === GraphicsInfo.Software ? 1 : 0"_s);
    background.children = *accumulated;

    Element foreground;
    foreground.type = "Item";
    foreground.id = u"_glow_fg_%1"_s.arg(n);
    foreground.properties.insert("anchors.fill", "parent");
    foreground.properties.insert("layer.enabled", true);
    foreground.properties.insert("opacity", 0);
    foreground.children.append(foregroundGlow);

    Element shader;
    shader.type = "ShaderEffect";
    shader.properties.insert("anchors.fill", "parent");
    shader.properties.insert("property var source", foreground.id);
    shader.properties.insert("property var background", background.id);
    shader.properties.insert("property int blendMode", m_outerGlowBlends.value(glow.id).mode);
    shader.properties.insert("fragmentShader", u"\"blend.frag.qsb\""_s);
    *accumulated = { background, foreground, shader };
    m_needsBlendShader = true;
}

// The area a gradient stroke effect (FrFX) paints, in layer coordinates: the
// outline of the layer's transparency stroked at the effect's position
// (outside, centre or inside). Empty when the layer has no known outline: a
// raster layer is stroked around its rectangle only when it is fully opaque.
static QPainterPath gradientStrokeEffectOutline(const QPsdAbstractLayerItem *item, const QPsdBorder *border)
{
    QPainterPath outline;
    if (const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item)) {
        const auto info = shape->pathInfo();
        // A vector stroke (vstk) is part of the layer's pixels
        const QPen pen = shape->pen();
        const qreal penWidth = pen.style() == Qt::NoPen ? 0 : std::max<qreal>(1, pen.widthF());
        qreal grow = 0;
        switch (shape->strokeAlignment()) {
        case QPsdShapeLayerItem::StrokeCenter: grow = penWidth / 2; break;
        case QPsdShapeLayerItem::StrokeOutside: grow = penWidth; break;
        default: break;
        }
        switch (info.type) {
        case QPsdAbstractLayerItem::PathInfo::Rectangle:
            outline.addRect(info.rect.adjusted(-grow, -grow, grow, grow));
            break;
        case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: {
            const QRectF r = info.rect.adjusted(-grow, -grow, grow, grow);
            const qreal radius = info.radius > 0 ? info.radius + grow : 0;
            if (radius > 0)
                outline.addRoundedRect(r, radius, radius);
            else
                outline.addRect(r);
            break; }
        case QPsdAbstractLayerItem::PathInfo::Path:
            outline = info.path;
            if (grow > 0) {
                QPainterPathStroker stroker;
                stroker.setWidth(grow * 2);
                stroker.setJoinStyle(pen.joinStyle());
                stroker.setCapStyle(pen.capStyle());
                outline = outline.united(stroker.createStroke(info.path)).simplified();
            }
            break;
        case QPsdAbstractLayerItem::PathInfo::None:
            break;
        }
    } else if (item->type() == QPsdAbstractLayerItem::Image) {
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
            outline.addRect(QRectF(QPointF(0, 0), QSizeF(item->rect().size())));
    }
    if (outline.isEmpty())
        return {};

    const qreal size = border->size();
    QPainterPathStroker stroker;
    stroker.setJoinStyle(Qt::MiterJoin);
    switch (border->position()) {
    case QPsdBorder::Center:
        stroker.setWidth(size);
        return stroker.createStroke(outline);
    case QPsdBorder::Inner:
        stroker.setWidth(size * 2);
        return stroker.createStroke(outline).intersected(outline);
    case QPsdBorder::Outer:
    default:
        stroker.setWidth(size * 2);
        return stroker.createStroke(outline).subtracted(outline);
    }
}

// True for a vector shape (with a path) whose own fill is a pattern (PtFl or
// a vscg pattern), drawn by outputShape() as a tiled ShapePath fill item.
static bool hasPatternPathFill(const QPsdAbstractLayerItem *item)
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item);
    return shape && !shape->vscgPatternId().isEmpty()
        && shape->pathInfo().type != QPsdAbstractLayerItem::PathInfo::None;
}

// True for a vector shape whose own vector stroke (vstk) is painted with a
// pattern. ShapePath strokes and Rectangle borders only take a colour.
static bool hasPatternStroke(const QPsdShapeLayerItem *shape)
{
    return shape && !shape->strokePatternId().isEmpty()
        && shape->pen().style() != Qt::NoPen;
}

// Pattern paint on a vector shape that outputShape() draws natively: the
// pattern tile, tiled by a ShapePath fill item, needs a GPU scene graph, so
// NoGPU (and Qt for MCUs) still leaves it out, as it does a pattern whose
// image the file does not carry.
static bool canTilePattern(const QPsdExporterTreeItemModel *model,
                           QPsdQmlExporterPlugin::EffectMode mode, const QString &patternId)
{
    if (mode == QPsdQmlExporterPlugin::NoGPU || patternId.isEmpty())
        return false;
    const auto *gui = model ? model->guiLayerTreeItemModel() : nullptr;
    return gui && !gui->patternImage(patternId).isNull();
}

static bool hasShapePath(const QPsdAbstractLayerItem *item)
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item);
    return shape && shape->pathInfo().type != QPsdAbstractLayerItem::PathInfo::None;
}

// A Normal pattern overlay (lfx2 patternFill) of a vector shape
static bool drawsPatternOverlay(const QPsdAbstractLayerItem *item, const QPsdExporterTreeItemModel *model,
                                QPsdQmlExporterPlugin::EffectMode mode)
{
    const QPsdPatternFill *pf = item->patternFill();
    return pf && hasShapePath(item) && pf->blendMode() == QPsdBlend::Normal
        && canTilePattern(model, mode, pf->patternID());
}

// A Normal pattern stroke effect (FrFX) of a vector shape
static bool drawsPatternBorder(const QPsdAbstractLayerItem *item, const QPsdBorder *border,
                               const QPsdExporterTreeItemModel *model, QPsdQmlExporterPlugin::EffectMode mode)
{
    return border && border->fillType() == QPsdBorder::Pattern && border->patternFill()
        && hasShapePath(item) && border->blendMode() == QPsdBlend::Normal
        && canTilePattern(model, mode, border->patternFill()->patternID());
}

// A fill brush that holds a sampled texture instead of a colour or a
// QGradient: only the diamond gradient makes one
// (src/psdgui/qpsdshapelayeritem.cpp). A gradient overlay
// (effectiveGradient()) is drawn in its place.
static bool hasDiamondTextureFill(const QPsdShapeLayerItem *shape)
{
    return shape->brush().style() == Qt::TexturePattern;
}

// Fills and vector strokes of a shape layer that Qt Quick items cannot draw
// are left out of the export, never painted into an image (see
// docs/export_policy.md): the shape is emitted without them. A pattern fill
// image of a fill layer without a path is drawn natively (outputShapeItem()).
// An enabled bevel and emboss effect (lfx2 / lmfx ebbl, or the legacy lrFX
// bevl when the layer has no lfx2 / lmfx), with the layer effects switched on
static bool hasBevelEmboss(const QPsdAbstractLayerItem *item)
{
    const auto info = item->record().additionalLayerInformation();
    for (const QByteArray &key : { "lmfx"_ba, "lfx2"_ba }) {
        if (!info.contains(key))
            continue;
        const QVariant v = info.value(key);
        if (!v.canConvert<QPsdDescriptor>())
            return false;
        const auto fx = v.value<QPsdDescriptor>().data();
        if (!fx.value("masterFXSwitch", true).toBool())
            return false;
        const QVariant ebbl = fx.value("ebbl");
        return ebbl.canConvert<QPsdDescriptor>()
            && ebbl.value<QPsdDescriptor>().data().value("enab", false).toBool();
    }
    // effects() holds the legacy lrFX effects only
    for (const QVariant &effect : item->effects()) {
        if (effect.metaType() == QMetaType::fromType<QPsdBevlEffect>()
            && effect.value<QPsdBevlEffect>().isEnabled())
            return true;
    }
    return false;
}

namespace {
// The enabled ebbl descriptor of the layer's lmfx / lfx2 effects; empty when
// the layer has none or the effects are switched off. A legacy lrFX bevel is
// not decoded here: it stays reported as a whole.
QHash<QByteArray, QVariant> bevelDescriptor(const QPsdAbstractLayerItem *item)
{
    const auto info = item->record().additionalLayerInformation();
    for (const QByteArray &key : { "lmfx"_ba, "lfx2"_ba }) {
        if (!info.contains(key))
            continue;
        const QVariant v = info.value(key);
        if (!v.canConvert<QPsdDescriptor>())
            return {};
        const auto fx = v.value<QPsdDescriptor>().data();
        if (!fx.value("masterFXSwitch", true).toBool() || !fx.value("ebbl").canConvert<QPsdDescriptor>())
            return {};
        const auto ebbl = fx.value("ebbl").value<QPsdDescriptor>().data();
        return ebbl.value("enab", false).toBool() ? ebbl : QHash<QByteArray, QVariant>();
    }
    return {};
}

QByteArray bevelEnum(const QHash<QByteArray, QVariant> &ebbl, const QByteArray &key)
{
    const auto it = ebbl.constFind(key);
    if (it == ebbl.constEnd() || it->metaType() != QMetaType::fromType<QPsdEnum>())
        return {};
    return it->value<QPsdEnum>().value();
}

// True when the curve under `key` (TrnS: the gloss contour) maps a value to
// itself: Photoshop's "Linear" contour, (0, 0) - (255, 255), or no curve
bool bevelCurveIsLinear(const QHash<QByteArray, QVariant> &ebbl, const QByteArray &key)
{
    const QVariant contour = ebbl.value(key);
    if (!contour.canConvert<QPsdDescriptor>())
        return true;
    const auto curve = contour.value<QPsdDescriptor>().data().value("Crv ").toList();
    if (curve.isEmpty())
        return true;
    if (curve.size() != 2)
        return false;
    const auto point = [&](int i, const QByteArray &axis) {
        return fxUnitValue(curve.at(i).value<QPsdDescriptor>().data(), axis, -1.0);
    };
    return qFuzzyIsNull(point(0, "Hrzn")) && qFuzzyIsNull(point(0, "Vrtc"))
        && qFuzzyCompare(point(1, "Hrzn"), 255.0) && qFuzzyCompare(point(1, "Vrtc"), 255.0);
}

// The bevel size bevel.frag softens the layer alpha by, in document pixels:
// the size of an inner bevel; the half inside the layer of an emboss or a
// pillow emboss (a half rounds up). 0 for the styles that are not drawn.
qreal bevelRadius(const QHash<QByteArray, QVariant> &ebbl)
{
    const qreal size = fxBounded(fxUnitValue(ebbl, "blur"), 0.0, 250.0, 0.0);
    const QByteArray style = bevelEnum(ebbl, "bvlS");
    if (style == "InrB")
        return size;
    if (style == "Embs" || style == "PlEb")
        return std::floor((size + 1.0) / 2.0);
    return 0.0; // Outer Bevel (OtrB), Stroke Emboss (strokeEmboss)
}
} // namespace

// Bevel and emboss is drawn on the layers whose item carries its own
// layer.effect chain (image and shape layers) whenever the effect mode can
// run shaders, for what was checked against Photoshop's composites: the
// technique Smooth of the styles Inner Bevel, Emboss and Pillow Emboss (of
// the last two the half inside the layer). Everything else keeps the report
// of the whole effect (reportUnsupportedEffects()): Outer Bevel and Stroke
// Emboss, the techniques Chisel Hard and Chisel Soft, a size under one
// pixel, a legacy (lrFX) bevel, text and group layers and NoGPU.
bool QPsdQmlExporterPlugin::drawsBevel(const QPsdAbstractLayerItem *item) const
{
    if (!item || effectMode() == NoGPU)
        return false;
    if (item->type() != QPsdAbstractLayerItem::Image && item->type() != QPsdAbstractLayerItem::Shape)
        return false;
    // The image a Native Button's export hint names is saved with its
    // effects (saveLayerImage())
    if (isMergedSourceLayer(item))
        return false;
    const auto ebbl = bevelDescriptor(item);
    if (ebbl.isEmpty() || bevelEnum(ebbl, "bvlT") != "SfBL")
        return false;
    return bevelRadius(ebbl) >= 1.0;
}

// Bevel and Emboss (ebbl) as two ShaderEffect passes of bevel.frag.qsb. The
// model was fitted to Photoshop's composites of psd-zoo bevel/*.psd, which
// it reproduces within a few levels: the layer alpha is softened by a box of
// the size applied twice, along x and y; the gradient of that field times
// size * depth is the slope of the bevelled surface, lit by a light at the
// effect's (or the document's global) angle and altitude; where the surface
// is lighter than the flat layer the highlight colour is blended in, where
// it is darker the shadow colour, each with its blend mode and opacity,
// inside the layer's coverage. The final pass is a layer.effect of the
// element; a hidden child pass renders the row half of the separable field
// into a float ShaderEffectSource. Nothing is baked or precomputed.
// Not drawn and reported: the half of an Emboss or Pillow Emboss outside the
// layer, Soften, a gloss contour other than linear, the Contour and Texture
// sub-effects and the Dissolve blend mode. As for the inner glow, the
// layer.effect is off on the software scene graph, which runs no
// ShaderEffect.
void QPsdQmlExporterPlugin::applyBevel(const QPsdAbstractLayerItem *item, Element *element) const
{
    if (!drawsBevel(item))
        return;
    const auto ebbl = bevelDescriptor(item);
    const QByteArray style = bevelEnum(ebbl, "bvlS");
    const bool down = bevelEnum(ebbl, "bvlD") == "Out ";
    const qreal size = fxBounded(fxUnitValue(ebbl, "blur"), 0.0, 250.0, 0.0);
    const qreal depth = fxBounded(fxUnitValue(ebbl, "srgR", 100.0) / 100.0, 0.01, 10.0, 1.0);
    qreal angle = fxUnitValue(ebbl, "lagl", 120.0);
    qreal altitude = fxUnitValue(ebbl, "Lald", 30.0);
    if (ebbl.value("uglg", false).toBool()) {
        if (const auto *guiModel = model()->guiLayerTreeItemModel()) {
            angle = guiModel->globalLightAngle();
            altitude = guiModel->globalLightAltitude();
        }
    }
    angle = qIsFinite(angle) ? std::fmod(angle, 360.0) : 120.0;
    altitude = fxBounded(altitude, 0.0, 90.0, 30.0);

    const auto color = [&](const QByteArray &key, const QColor &fallback) {
        const QColor c = QtPsdGui::descriptorColor(ebbl.value(key));
        return c.isValid() ? c : fallback;
    };
    const auto blendMode = [&](const QByteArray &key, QPsdBlend::Mode fallback, const QString &what) {
        const QByteArray mode = bevelEnum(ebbl, key);
        QPsdBlend::Mode ret = mode.isEmpty() ? fallback : QPsdBlend::from(mode);
        if (ret == QPsdBlend::Dissolve) {
            reportUnsupported(item, u"bevel and emboss effect %1 blend mode Dissolve"_s.arg(what));
            ret = QPsdBlend::Normal;
        }
        return ret;
    };
    const QColor highlightColor = color("hglC", Qt::white);
    const QColor shadowColor = color("sdwC", Qt::black);
    const QPsdBlend::Mode highlightMode = blendMode("hglM", QPsdBlend::Screen, u"highlight"_s);
    const QPsdBlend::Mode shadowMode = blendMode("sdwM", QPsdBlend::Multiply, u"shadow"_s);
    const qreal highlightOpacity = fxBounded(fxUnitValue(ebbl, "hglO", 75.0) / 100.0, 0.0, 1.0, 0.75);
    const qreal shadowOpacity = fxBounded(fxUnitValue(ebbl, "sdwO", 75.0) / 100.0, 0.0, 1.0, 0.75);

    if (style == "Embs")
        reportUnsupported(item, u"bevel and emboss effect emboss outer half"_s);
    else if (style == "PlEb")
        reportUnsupported(item, u"bevel and emboss effect pillow emboss outer half"_s);
    if (fxUnitValue(ebbl, "Sftn") > 0.0)
        reportUnsupported(item, u"bevel and emboss effect soften"_s);
    if (!bevelCurveIsLinear(ebbl, "TrnS"))
        reportUnsupported(item, u"bevel and emboss effect gloss contour"_s);
    if (ebbl.value("useShape", false).toBool())
        reportUnsupported(item, u"bevel and emboss effect contour"_s);
    if (ebbl.value("useTexture", false).toBool())
        reportUnsupported(item, u"bevel and emboss effect texture"_s);

    // Distances are in texels of the layer texture, one per item pixel
    const qreal radius = qMin(250.0, bevelRadius(ebbl) * unitScale);
    const qreal slope = radius * depth * (down ? -1.0 : 1.0);
    // The unit vector to the light: x right, y down, z towards the viewer
    const qreal a = qDegreesToRadians(angle);
    const qreal alt = qDegreesToRadians(altitude);
    const QString light = u"Qt.vector3d(%1, %2, %3)"_s
        .arg(qCos(alt) * qCos(a), 0, 'f', 6).arg(-qCos(alt) * qSin(a), 0, 'f', 6).arg(qSin(alt), 0, 'f', 6);

    const QString prefix = u"_bevel_%1"_s.arg(m_bevelCounter++);
    const auto addPass = [&](Element *effect, int pass, const QString &image) {
        effect->type = "ShaderEffect";
        effect->properties.insert("fragmentShader", u"\"bevel.frag.qsb\""_s);
        effect->properties.insert("property var image", image);
        effect->properties.insert("property int bevelPass", pass);
        effect->properties.insert("property real radius", radius);
        effect->properties.insert("property real slope", slope);
        effect->properties.insert("property real texW", u"width"_s);
        effect->properties.insert("property real texH", u"height"_s);
        effect->properties.insert("property vector3d light", light);
        effect->properties.insert("property color highlightColor", u"\"%1\""_s.arg(highlightColor.name(QColor::HexRgb)));
        effect->properties.insert("property color shadowColor", u"\"%1\""_s.arg(shadowColor.name(QColor::HexRgb)));
        effect->properties.insert("property real highlightOpacity", highlightOpacity);
        effect->properties.insert("property real shadowOpacity", shadowOpacity);
        effect->properties.insert("property int highlightMode", innerGlowBlendIndex(highlightMode));
        effect->properties.insert("property int shadowMode", innerGlowBlendIndex(shadowMode));
    };

    Element effect;
    Element shader;
    shader.id = prefix + "_p0"_L1;
    addPass(&shader, 0, u"parent.source"_s);
    shader.properties.insert("anchors.fill", "parent");
    shader.properties.insert("blending", false);
    shader.properties.insert("property var source", u"parent.source"_s);
    Element texture;
    texture.type = "ShaderEffectSource";
    texture.id = shader.id + "_tex"_L1;
    texture.properties.insert("anchors.fill", "parent");
    texture.properties.insert("sourceItem", shader.id);
    texture.properties.insert("hideSource", true);
    texture.properties.insert("visible", false);
    // The derivative is signed
    texture.properties.insert("format", u"ShaderEffectSource.RGBA32F"_s);
    texture.properties.insert("textureSize", u"Qt.size(width, height)"_s);
    effect.children.append(shader);
    effect.children.append(texture);
    addPass(&effect, 1, texture.id);
    effect.properties.insert("property var source", u"null"_s);
    // Not uniforms: the decoded parameters, for readers of the QML
    effect.properties.insert("property string bevelStyle", u"\"%1\""_s.arg(QString::fromLatin1(style)));
    effect.properties.insert("property real bevelSize", size);
    effect.properties.insert("property real bevelDepth", depth * 100.0);
    effect.properties.insert("property real bevelAngle", angle);
    effect.properties.insert("property real bevelAltitude", altitude);
    effect.properties.insert("property bool bevelDown", down);
    element->layers.append(effect);
    // No ShaderEffect on the software scene graph: show the layer as is
    element->properties.insert("layer.enabled", innerGlowLayerEnabled);
    m_needsBevelShader = true;
}

// A diamond gradient fill (GdFl Type Dmnd) is drawn by a ShaderEffect of
// diamond.frag.qsb outside NoGPU (no ShaderEffect there, nor in Qt for MCUs)
bool QPsdQmlExporterPlugin::drawsDiamondFill(const QPsdShapeLayerItem *shape) const
{
    if (!shape || effectMode() == NoGPU || !hasDiamondTextureFill(shape) || effectiveGradient(shape))
        return false;
    const auto fill = shape->fillGradient();
    return fill.type == "Dmnd" && fill.lut.size() >= 2 && fill.extent > 0;
}

// The ShaderEffect drawing the diamond gradient fill of the shape over an
// item of docSize document pixels placed at the layer rect. It samples the
// gradient's ramp (QPsdShapeLayerItem::FillGradient::lut: colour and
// opacity stops, interpolation method and reverse applied) from a 1-D LUT
// image; the geometry is the one qtpsd decodes (centre with the offset,
// angle, extent with the scale), sampled like QPsdView's diamond brush. With
// clipToSource the effect is a layer.effect and keeps the alpha of the item
// it is applied to (a white fill-only shape of the layer's path).
bool QPsdQmlExporterPlugin::diamondFillEffect(const QPsdShapeLayerItem *shape, const QSizeF &docSize,
                                              bool clipToSource, Element *effect) const
{
    const auto fill = shape->fillGradient();
    QImage lut(int(fill.lut.size()), 1, QImage::Format_ARGB32);
    for (int i = 0; i < fill.lut.size(); ++i)
        lut.setPixel(i, 0, fill.lut.at(i));
    const QString file = imageStore.save(imageFileName(shape->name() + "_diamond_lut"_L1, "PNG"_L1), lut, "PNG");
    if (file.isEmpty()) {
        // Not drawn after all: left out and reported
        reportUnsupported(shape, u"diamond gradient fill"_s);
        return false;
    }

    const int n = m_diamondCounter++;
    effect->type = "ShaderEffect";
    effect->properties.insert("fragmentShader", u"\"diamond.frag.qsb\""_s);
    effect->properties.insert("property real docW", docSize.width());
    effect->properties.insert("property real docH", docSize.height());
    effect->properties.insert("property real centerX", fill.center.x());
    effect->properties.insert("property real centerY", fill.center.y());
    const qreal angle = qDegreesToRadians(fill.angle);
    effect->properties.insert("property real cosA", std::cos(angle));
    effect->properties.insert("property real sinA", std::sin(angle));
    effect->properties.insert("property real extent", fill.extent);
    effect->properties.insert("property real lutSize", lut.width());
    effect->properties.insert("property real coverage", clipToSource ? 1.0 : 0.0);
    bool dither = false;
    const auto info = shape->record().additionalLayerInformation();
    if (info.value("GdFl").canConvert<QPsdDescriptor>())
        dither = info.value("GdFl").value<QPsdDescriptor>().data().value("Dthr").toBool();
    effect->properties.insert("property real dither", dither ? 1.0 : 0.0);

    Element lutImage;
    lutImage.type = "Image";
    lutImage.id = u"_diamond_%1_lut"_s.arg(n);
    lutImage.properties.insert("source", u"\"images/%1\""_s.arg(file));
    lutImage.properties.insert("smooth", false);
    lutImage.properties.insert("visible", false);
    effect->children.append(lutImage);
    effect->properties.insert("property var lut", lutImage.id);
    // Without a layer the 'source' sampler is unused but has to be bound
    if (!clipToSource)
        effect->properties.insert("property var source", lutImage.id);
    m_needsDiamondShader = true;
    return true;
}

// The diamond gradient fill of a shape layer with a path: a fill-only Shape
// of the path, white, under the shape's own items (its stroke), with the
// diamond ShaderEffect as its layer.effect. The software scene graph runs no
// ShaderEffect; the Shape is hidden there (the fill is missing, as before).
void QPsdQmlExporterPlugin::outputDiamondPathFill(const QModelIndex &shapeIndex, Element *element, ImportData *imports) const
{
    const QPsdShapeLayerItem *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    const auto path = shape->pathInfo();
    if (!drawsDiamondFill(shape) || path.type == QPsdAbstractLayerItem::PathInfo::None)
        return;
    QPainterPath area = path.path;
    if (area.isEmpty()) {
        if (path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle)
            area.addRoundedRect(path.rect, path.radius, path.radius);
        else
            area.addRect(path.rect);
    }
    const QSizeF docSize = shape->rect().size();
    Element effect;
    if (!diamondFillEffect(shape, docSize, true, &effect))
        return;
    imports->insert("QtQuick.Shapes");
    Element fillShape;
    fillShape.type = "Shape";
    outputRect(QRectF(QPointF(0, 0), docSize), &fillShape);
    fillShape.properties.insert("z", -1);
    fillShape.properties.insert("visible", u"GraphicsInfo.api !== GraphicsInfo.Software"_s);
    Element shapePath;
    shapePath.type = "ShapePath";
    shapePath.properties.insert("strokeWidth", -1);
    shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
    shapePath.properties.insert("fillColor", u"\"white\""_s);
    if (!outputPath(area, &shapePath)) {
        reportUnsupported(shape, u"diamond gradient fill"_s);
        return;
    }
    fillShape.children.append(shapePath);
    fillShape.layers.append(effect);
    // A feathered vector mask moved the shape's items into a blurred Item
    // (outputVectorMaskFeather()): the fill goes there too
    Element *parent = element;
    if (!element->children.isEmpty() && element->children.last().layers.size() == 1
        && element->children.last().layers.first().properties.contains("blurEnabled"_L1))
        parent = &element->children.last();
    parent->children.append(fillShape);
}

void QPsdQmlExporterPlugin::reportUnsupportedFills(const QPsdShapeLayerItem *shape) const
{
    // Drawn by outputShape() when the pattern can be tiled natively
    if (hasPatternPathFill(shape) && !canTilePattern(model(), effectMode(), shape->vscgPatternId()))
        reportUnsupported(shape, u"pattern fill"_s);
    if (hasPatternStroke(shape) && !canTilePattern(model(), effectMode(), shape->strokePatternId()))
        reportUnsupported(shape, u"pattern stroke"_s);
    if (hasDiamondTextureFill(shape) && !effectiveGradient(shape) && !drawsDiamondFill(shape))
        reportUnsupported(shape, u"diamond gradient fill"_s);
    if (shape->pen().style() != Qt::NoPen && shape->pen().brush().style() == Qt::TexturePattern)
        reportUnsupported(shape, u"diamond gradient stroke"_s);
}

// Layer effects of an image or shape layer that Qt Quick items do not draw
// are left out of the export, never painted into an image (see
// docs/export_policy.md). Natively drawn: color overlay (Normal) and drop
// shadow as MultiEffect / Qt5Compat effects outside NoGPU, the top-most
// solid stroke of an image layer as a Rectangle border, a gradient
// overlay of a shape layer as its fill gradient, satin on image and shape
// layers as satin.frag passes (drawsSatin()), the inner shadow as
// innershadow.frag passes (applyInnerShadows()), and the outer glow as
// outerglow.frag passes behind the layer (appendWithOuterGlow()).
// Without contentDrawn only outputBase() runs for the layer (a Native hint):
// what outputShape() and outputImage() would draw is left out as well.
void QPsdQmlExporterPlugin::reportUnsupportedEffects(const QPsdAbstractLayerItem *item, bool contentDrawn) const
{
    if (!item)
        return;
    const bool isImage = item->type() == QPsdAbstractLayerItem::Image;

    const auto borders = item->borders();
    bool first = true;
    for (const QPsdBorder *b : borders) {
        if (!b || !b->isEnable() || b->size() <= 0)
            continue;
        const bool nativeBorder = contentDrawn && first && isImage && b->fillType() == QPsdBorder::Solid
            && supportsRectangleBorder();
        first = false;
        if (nativeBorder || (contentDrawn && drawsPatternBorder(item, b, model(), effectMode())))
            continue;
        switch (b->fillType()) {
        case QPsdBorder::Gradient:
            // Drawn natively by outputGradientStrokeEffects() unless it
            // has no outline or is a diamond gradient
            if (!contentDrawn || gradientStrokeEffectOutline(item, b).isEmpty() || b->gradientType() == "Dmnd")
                reportUnsupported(item, u"gradient stroke effect"_s);
            else if (b->blendMode() != QPsdBlend::Normal && b->blendMode() != QPsdBlend::Invalid)
                reportUnsupported(item, u"gradient stroke effect blend mode"_s);
            break;
        case QPsdBorder::Pattern:  reportUnsupported(item, u"pattern stroke effect"_s); break;
        default:                   reportUnsupported(item, u"stroke effect"_s); break;
        }
    }

    const auto *guiModel = static_cast<const QPsdExporterTreeItemModel *>(model())->guiLayerTreeItemModel();
    const QList<ShadowGlowEffect> shadowGlows =
        shadowGlowEffects(item, guiModel ? guiModel->globalLightAngle() : 120.0);
    // Outside NoGPU applyInnerShadows() draws the inner shadow
    if (effectMode() == NoGPU && hasShadowGlow(shadowGlows, ShadowGlowEffect::InnerShadow))
        reportUnsupported(item, u"inner shadow effect"_s);
    // Outside NoGPU appendWithOuterGlow() draws the outer glow or reports it
    if ((effectMode() == NoGPU || !contentDrawn) && hasShadowGlow(shadowGlows, ShadowGlowEffect::OuterGlow))
        reportUnsupported(item, u"outer glow effect"_s);

    for (const auto &effect : item->effects()) {
        if (effect.metaType() != QMetaType::fromType<QPsdSofiEffect>())
            continue;
        const auto sofi = effect.value<QPsdSofiEffect>();
        const bool blendable = sofi.blendMode() == QPsdBlend::Mode::Normal
            || (effectMode() != Qt5Effects && innerGlowBlendIndex(sofi.blendMode()) >= 0);
        if (effectMode() == NoGPU || !blendable)
            reportUnsupported(item, u"color overlay effect"_s);
    }

    if (effectMode() == NoGPU && parseDropShadow(item->dropShadow()))
        reportUnsupported(item, u"drop shadow effect"_s);

    // A pattern overlay is drawn on a vector shape only; a fill layer
    // without a path draws it as its pattern fill image
    if (item->patternFill()) {
        const bool drawn = contentDrawn && item->type() == QPsdAbstractLayerItem::Shape
            && (!hasShapePath(item) || drawsPatternOverlay(item, model(), effectMode()));
        if (!drawn)
            reportUnsupported(item, u"pattern overlay effect"_s);
    }

    // Image layers get these from outputImage(); the inner glow
    // is drawn by applyInnerGlow() outside NoGPU, and a drawn satin
    // (drawsSatin()) is not reported
    if (!isImage || !contentDrawn) {
        if (!item->satin().isEmpty() && !drawsSatin(item))
            reportUnsupported(item, u"satin effect"_s);
        if (!item->innerGlow().isEmpty() && !drawsInnerGlowNatively(item))
            reportUnsupported(item, u"inner glow effect"_s);
    }

    // A shape layer draws its gradient overlay as its fill gradient and
    // outputImage() reports it for image layers; a Text or a group Item
    // has nothing to draw it with
    if ((!contentDrawn || item->type() == QPsdAbstractLayerItem::Text
         || item->type() == QPsdAbstractLayerItem::Folder)
        && item->hasGradientOverlay())
        reportUnsupported(item, u"gradient overlay effect"_s);

    // applyBevel() draws the styles and techniques bevel.frag covers
    if (hasBevelEmboss(item) && !drawsBevel(item))
        reportUnsupported(item, u"bevel and emboss effect"_s);
}

// A vector stroke painted with a gradient: a QGradient, or the texture a
// diamond gradient is rendered into. ShapePath strokes and Rectangle borders
// only take a colour, so such a stroke is drawn by outputBrushStroke().
static bool isBrushStroke(const QPen &pen)
{
    if (pen.style() == Qt::NoPen)
        return false;
    const QBrush brush = pen.brush();
    return brush.gradient() || brush.style() == Qt::TexturePattern;
}

// The pen the shape items are emitted with: no pen for a gradient stroke,
// which outputBrushStroke() adds on top of the shape, and none for a pattern
// stroke, which is left out (reportUnsupportedFills()).
static QPen quickStrokePen(const QPsdShapeLayerItem *shape)
{
    QPen pen = shape->pen();
    if (isBrushStroke(pen) || hasPatternStroke(shape))
        pen.setStyle(Qt::NoPen);
    return pen;
}

// The width a Rectangle border or ShapePath stroke gets: the pen's real
// width (QPen::width() rounds it, so a 1.5 px Figma stroke became 2 px), at
// least one pixel as computeStrokeWidth() keeps it
static qreal quickStrokeWidth(const QPen &pen, qreal unitScale)
{
    return std::max(1.0, pen.widthF() * unitScale);
}

// The area the vector stroke covers, in layer coordinates, with the stroke
// alignment applied as QPsdView paints it: centred on the path, or twice as
// wide and kept inside or outside the path.
static QPainterPath strokeOutline(const QPsdShapeLayerItem *shape)
{
    const auto info = shape->pathInfo();
    QPainterPath path;
    switch (info.type) {
    case QPsdAbstractLayerItem::PathInfo::None:
        path.addRect(QRectF(QPointF(0, 0), shape->rect().size()));
        break;
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
        path.addRect(info.rect);
        break;
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
        path.addRoundedRect(info.rect, info.radius, info.radius);
        break;
    case QPsdAbstractLayerItem::PathInfo::Path:
        path = info.path;
        break;
    }
    if (path.isEmpty())
        return {};

    QPen pen = shape->pen();
    const auto alignment = shape->strokeAlignment();
    if (alignment != QPsdShapeLayerItem::StrokeCenter) {
        pen.setWidthF(pen.widthF() * 2.0);
        // Dash lengths are in stroke widths
        if (pen.style() == Qt::CustomDashLine) {
            QList<qreal> pattern = pen.dashPattern();
            for (auto &v : pattern)
                v /= 2.0;
            pen.setDashPattern(pattern);
            pen.setDashOffset(pen.dashOffset() / 2.0);
        }
    }
    const QPainterPath stroke = QPainterPathStroker(pen).createStroke(path);
    switch (alignment) {
    case QPsdShapeLayerItem::StrokeInside:
        return stroke.intersected(path);
    case QPsdShapeLayerItem::StrokeOutside:
        return stroke.subtracted(path);
    case QPsdShapeLayerItem::StrokeCenter:
    default:
        return stroke;
    }
}

// Gradient vector strokes: Qt Quick Shapes cannot stroke with a gradient, so
// the stroke outline is appended to the shape element as a ShapePath filled
// with the gradient. A diamond gradient (a texture brush, no Qt Quick
// gradient) is left out (reportUnsupportedFills()).
bool QPsdQmlExporterPlugin::outputBrushStroke(const QPsdShapeLayerItem *shape, Element *element, ImportData *imports) const
{
    const QPen pen = shape->pen();
    if (!isBrushStroke(pen))
        return true;
    const QPainterPath outline = strokeOutline(shape);
    if (outline.isEmpty())
        return true;
    const QBrush brush = pen.brush();
    const QGradient *g = brush.gradient();
    const QTransform brushTransform = brush.transform();

    Element fillGradient;
    if (g) {
        auto appendStops = [&](Element *gradient) {
            int index = 0;
            for (const auto &stop : g->stops()) {
                Element stopElement;
                stopElement.type = "GradientStop";
                stopElement.properties.insert("position", stop.first);
                stopElement.properties.insert("color", gradientStopColor(shape, u"stroke"_s, index++, stop.second, imports));
                gradient->children.append(stopElement);
            }
        };
        switch (g->type()) {
        case QGradient::LinearGradient: {
            const auto linear = static_cast<const QLinearGradient *>(g);
            const QPointF start = brushTransform.map(linear->start());
            const QPointF end = brushTransform.map(linear->finalStop());
            fillGradient.type = "fillGradient: LinearGradient";
            fillGradient.properties.insert("x1", start.x() * horizontalScale);
            fillGradient.properties.insert("y1", start.y() * verticalScale);
            fillGradient.properties.insert("x2", end.x() * horizontalScale);
            fillGradient.properties.insert("y2", end.y() * verticalScale);
            appendStops(&fillGradient);
            break; }
        case QGradient::RadialGradient: {
            const auto radial = static_cast<const QRadialGradient *>(g);
            const QPointF center = brushTransform.map(radial->center());
            const QPointF focal = brushTransform.map(radial->focalPoint());
            const qreal radiusScale = std::sqrt(std::abs(brushTransform.determinant()))
                * std::max(horizontalScale, verticalScale);
            fillGradient.type = "fillGradient: RadialGradient";
            fillGradient.properties.insert("centerX", center.x() * horizontalScale);
            fillGradient.properties.insert("centerY", center.y() * verticalScale);
            fillGradient.properties.insert("centerRadius", radial->radius() * radiusScale);
            fillGradient.properties.insert("focalX", focal.x() * horizontalScale);
            fillGradient.properties.insert("focalY", focal.y() * verticalScale);
            fillGradient.properties.insert("focalRadius", radial->focalRadius() * radiusScale);
            appendStops(&fillGradient);
            break; }
        case QGradient::ConicalGradient: {
            const auto conical = static_cast<const QConicalGradient *>(g);
            const QPointF center = brushTransform.map(conical->center());
            fillGradient.type = "fillGradient: ConicalGradient";
            fillGradient.properties.insert("centerX", center.x() * horizontalScale);
            fillGradient.properties.insert("centerY", center.y() * verticalScale);
            fillGradient.properties.insert("angle", conical->angle());
            appendStops(&fillGradient);
            break; }
        default:
            break;
        }
    }

    // No Qt Quick gradient for this brush (diamond): the stroke is left out
    if (fillGradient.type.isEmpty())
        return true;

    imports->insert("QtQuick.Shapes");
    Element shapePath;
    shapePath.type = "ShapePath";
    shapePath.properties.insert("strokeWidth", 0);
    shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
    shapePath.children.append(fillGradient);
    if (!outputPath(outline, &shapePath))
        return false;
    // The element's coordinates are the layer's: a Shape takes the outline
    // as one more ShapePath, any other item as a child Shape
    if (element->type == "Shape"_L1) {
        element->children.append(shapePath);
    } else {
        Element shapeElement;
        shapeElement.type = "Shape";
        outputRect(QRectF(QPointF(0, 0), shape->rect().size()), &shapeElement);
        shapeElement.children.append(shapePath);
        element->children.append(shapeElement);
    }
    return true;
}

// Gradient stroke effects (FrFX): Qt Quick Shapes cannot stroke with a
// gradient, so each effect is appended as a ShapePath filled with the
// gradient, over the stroke area. The gradient box is the layer grown by the
// part of the stroke outside it; angle, scale, reverse and the Linear,
// Reflected, Radial and Angle types are applied; Diamond is not drawn
// (reportUnsupportedEffects()).
void QPsdQmlExporterPlugin::outputGradientStrokeEffects(const QPsdAbstractLayerItem *item, Element *element, ImportData *imports) const
{
    const auto borders = item->borders();
    const QRectF layerRect(QPointF(0, 0), QSizeF(item->rect().size()));
    for (const QPsdBorder *border : borders) {
        if (!border || !border->isEnable() || border->size() <= 0
            || border->fillType() != QPsdBorder::Gradient || border->gradientType() == "Dmnd")
            continue;
        const QPainterPath outline = gradientStrokeEffectOutline(item, border);
        const auto spec = QtPsdGui::gradientSpecFromDescriptor(border->gradient(), border->gradientMethod(),
                                                              border->isGradientReversed());
        QGradientStops stops = QtPsdGui::gradientStops(spec);
        if (outline.isEmpty() || layerRect.isEmpty() || stops.isEmpty())
            continue;

        const qreal size = border->size();
        const QByteArray type = border->gradientType();
        const qreal outset = border->position() == QPsdBorder::Outer ? size
                : border->position() == QPsdBorder::Center ? size / 2.0 : 0.0;
        const QRectF gbox = layerRect.adjusted(-outset, -outset, outset, outset);
        const qreal angle = qDegreesToRadians(border->gradientAngle());
        const qreal scale = border->gradientScale();
        const QPointF dir(std::cos(angle), -std::sin(angle));
        const QPointF c = gbox.center();

        Element gradient;
        if (type == "Rdl ") {
            const qreal radius = std::hypot(gbox.width() / 2, gbox.height() / 2) * scale;
            gradient.type = "fillGradient: RadialGradient";
            gradient.properties.insert("centerX", c.x() * horizontalScale);
            gradient.properties.insert("centerY", c.y() * verticalScale);
            gradient.properties.insert("centerRadius", radius * std::max(horizontalScale, verticalScale));
            gradient.properties.insert("focalX", c.x() * horizontalScale);
            gradient.properties.insert("focalY", c.y() * verticalScale);
            gradient.properties.insert("focalRadius", 0);
        } else if (type == "Angl") {
            // Counterclockwise from the angle, as a ConicalGradient
            gradient.type = "fillGradient: ConicalGradient";
            gradient.properties.insert("centerX", c.x() * horizontalScale);
            gradient.properties.insert("centerY", c.y() * verticalScale);
            gradient.properties.insert("angle", border->gradientAngle());
        } else {
            const qreal lin = std::max(1e-6, (std::abs(gbox.width() * dir.x()) + std::abs(gbox.height() * dir.y())) * scale);
            const QPointF start = c - dir * lin / 2;
            const QPointF end = c + dir * lin / 2;
            gradient.type = "fillGradient: LinearGradient";
            gradient.properties.insert("x1", start.x() * horizontalScale);
            gradient.properties.insert("y1", start.y() * verticalScale);
            gradient.properties.insert("x2", end.x() * horizontalScale);
            gradient.properties.insert("y2", end.y() * verticalScale);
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
        const qreal opacity = std::clamp(border->opacity(), 0.0, 1.0);
        for (const auto &stop : std::as_const(stops)) {
            QColor color = stop.second;
            color.setAlphaF(color.alphaF() * opacity);
            Element stopElement;
            stopElement.type = "GradientStop";
            stopElement.properties.insert("position", stop.first);
            stopElement.properties.insert("color", u"\"%1\""_s.arg(color.name(QColor::HexArgb)));
            gradient.children.append(stopElement);
        }

        imports->insert("QtQuick.Shapes");
        Element shapePath;
        shapePath.type = "ShapePath";
        shapePath.properties.insert("strokeWidth", 0);
        shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
        shapePath.children.append(gradient);
        if (!outputPath(outline, &shapePath))
            continue;
        Element shapeElement;
        shapeElement.type = "Shape";
        outputRect(layerRect, &shapeElement);
        shapeElement.children.append(shapePath);
        element->children.append(shapeElement);
    }
}

bool QPsdQmlExporterPlugin::outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports) const
{
    const QPsdShapeLayerItem *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    const auto path = shape->pathInfo();
    // Effects Qt Quick items do not draw (stroke effects, a pattern overlay
    // on a vector shape, ...) are left out and reported
    reportUnsupportedEffects(shape);
    // So are a diamond gradient stroke and fill, and pattern paint that
    // cannot be tiled natively: the shape is emitted without them
    reportUnsupportedFills(shape);
    // The shape is emitted without a gradient stroke (see quickStrokePen()),
    // which is then drawn on top of it as a filled outline
    if (!outputShapeItem(shapeIndex, element, imports))
        return false;

    // Pattern paint (pattern fill and pattern vector stroke, pattern overlay
    // and pattern stroke effects) is tiled natively: only the pattern tile
    // is exported as an image, a ShaderEffectSource of it wraps with Repeat
    // and fills a ShapePath of the area the paint covers. The fillTransform
    // carries the pattern scale, angle and phase and anchors the tiling at
    // the document origin, as Photoshop (and QPsdView) do. The paint is
    // appended to the layer's element, whose coordinates are the layer's.
    const auto outputPatternPaint = [&](const QString &kind, const QString &patternId, qreal scale,
                                        qreal angle, const QPointF &phase, const QPainterPath &area,
                                        qreal opacity, bool below) {
        if (area.isEmpty() || !canTilePattern(model(), effectMode(), patternId))
            return;
        const QImage tile = model()->guiLayerTreeItemModel()->patternImage(patternId);
        const QString file = imageStore.save(imageFileName(u"pattern_"_s + patternId, "PNG"_L1), tile, "PNG");
        if (file.isEmpty())
            return;
        imports->insert("QtQuick.Shapes");
        const QString id = u"_pattern_%1_%2"_s.arg(kind).arg(shape->id());

        Element paint;
        paint.type = "Shape";
        outputRect(QRectF(QPointF(0, 0), shape->rect().size()), &paint);
        // A fill goes under the shape's own items (its stroke)
        if (below)
            paint.properties.insert("z", -1);
        if (opacity < 1.0)
            paint.properties.insert("opacity", std::max(0.0, opacity));

        Element tileImage;
        tileImage.type = "Image";
        tileImage.id = id + "_tile"_L1;
        tileImage.properties.insert("source", u"\"images/%1\""_s.arg(file));
        tileImage.properties.insert("visible", false);
        paint.children.append(tileImage);

        Element source;
        source.type = "ShaderEffectSource";
        source.id = id;
        source.properties.insert("sourceItem", tileImage.id);
        source.properties.insert("wrapMode", "ShaderEffectSource.Repeat"_L1);
        source.properties.insert("visible", false);
        source.properties.insert("width", tile.width());
        source.properties.insert("height", tile.height());
        paint.children.append(source);

        // Tile pixels -> layer pixels -> element coordinates
        QStringList transforms;
        if (horizontalScale != 1.0 || verticalScale != 1.0)
            transforms.append(u"PlanarTransform.fromScale(%1, %2)"_s.arg(horizontalScale).arg(verticalScale));
        const QPointF origin = -QPointF(shape->rect().topLeft());
        if (!origin.isNull())
            transforms.append(u"PlanarTransform.fromTranslate(%1, %2)"_s.arg(origin.x()).arg(origin.y()));
        // Photoshop turns the pattern counterclockwise
        if (angle != 0)
            transforms.append(u"PlanarTransform.fromRotate(%1)"_s.arg(-angle));
        if (!phase.isNull())
            transforms.append(u"PlanarTransform.fromTranslate(%1, %2)"_s.arg(phase.x()).arg(phase.y()));
        if (scale > 0 && scale != 1.0)
            transforms.append(u"PlanarTransform.fromScale(%1, %1)"_s.arg(scale));

        Element shapePath;
        shapePath.type = "ShapePath";
        shapePath.properties.insert("strokeWidth", 0);
        shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
        // A transparent fill colour switches the fill item off, any other
        // colour is replaced by the fill item: the pattern's mean colour.
        // The software scene graph has no texture fills and would paint the
        // colour instead, so there the pattern stays left out.
        qreal r = 0, g = 0, b = 0, a = 0;
        const QImage argb = tile.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < argb.height(); ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
            for (int x = 0; x < argb.width(); ++x) {
                const qreal alpha = qAlpha(line[x]);
                r += qRed(line[x]) * alpha;
                g += qGreen(line[x]) * alpha;
                b += qBlue(line[x]) * alpha;
                a += alpha;
            }
        }
        const QColor mean = a > 0 ? QColor(qRound(r / a), qRound(g / a), qRound(b / a)) : QColor(Qt::black);
        shapePath.properties.insert("fillColor", u"%1.GraphicsInfo.api === GraphicsInfo.Software ? \"transparent\" : \"%2\""_s
                                                     .arg(id, mean.name(QColor::HexRgb)));
        shapePath.properties.insert("fillItem", id);
        if (!transforms.isEmpty()) {
            QString transform = transforms.takeFirst();
            for (const QString &t : std::as_const(transforms))
                transform += u".times(%1)"_s.arg(t);
            shapePath.properties.insert("fillTransform", transform);
        }
        if (!outputPath(area, &shapePath))
            return;
        paint.children.append(shapePath);
        element->children.append(paint);
    };

    // The vector path of the shape, in layer coordinates
    QPainterPath fillArea;
    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::None:
        break;
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
        fillArea.addRect(path.rect);
        break;
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
        fillArea.addRoundedRect(path.rect, path.radius, path.radius);
        break;
    case QPsdAbstractLayerItem::PathInfo::Path:
        fillArea = path.path;
        break;
    }
    const auto borders = shape->borders();
    const bool drawsBorder = std::any_of(borders.cbegin(), borders.cend(), [&](const QPsdBorder *b) {
        return drawsPatternBorder(shape, b, model(), effectMode());
    });
    const bool drawsOverlay = drawsPatternOverlay(shape, model(), effectMode());
    const QPainterPath strokeArea = shape->pen().style() != Qt::NoPen
            && (hasPatternStroke(shape) || drawsOverlay || drawsBorder)
            ? strokeOutline(shape) : QPainterPath();
    if (hasPatternPathFill(shape)) {
        outputPatternPaint(u"fill"_s, shape->vscgPatternId(), shape->vscgPatternScale(),
                           shape->vscgPatternAngle(), {}, fillArea, 1.0, true);
    }
    if (hasPatternStroke(shape)) {
        // The stroke opacity is kept in the pen colour's alpha
        outputPatternPaint(u"stroke"_s, shape->strokePatternId(), shape->strokePatternScale(),
                           shape->strokePatternAngle(), shape->strokePatternPhase(), strokeArea,
                           shape->pen().color().alphaF(), false);
    }
    // The layer's content: its fill and its vector stroke
    QPainterPath contentArea = fillArea;
    if (!strokeArea.isEmpty())
        contentArea = contentArea.united(strokeArea);
    if (drawsOverlay) {
        const QPsdPatternFill *pf = shape->patternFill();
        outputPatternPaint(u"overlay"_s, pf->patternID(), pf->scale() / 100.0, pf->angle(), pf->phase(),
                           contentArea, pf->opacity(), false);
    }
    // Stroke effects around the content, the top-most one last
    for (qsizetype i = drawsBorder ? borders.size() - 1 : -1; i >= 0; --i) {
        const QPsdBorder *border = borders.at(i);
        if (!border || !border->isEnable() || border->size() <= 0
            || !drawsPatternBorder(shape, border, model(), effectMode()))
            continue;
        const qreal size = border->size();
        QPainterPathStroker stroker;
        stroker.setJoinStyle(Qt::RoundJoin);
        stroker.setCapStyle(Qt::RoundCap);
        stroker.setWidth(border->position() == QPsdBorder::Center ? size : 2.0 * size);
        const QPainterPath ring = stroker.createStroke(contentArea);
        QPainterPath area;
        switch (border->position()) {
        case QPsdBorder::Outer:  area = ring.subtracted(contentArea); break;
        case QPsdBorder::Inner:  area = ring.intersected(contentArea); break;
        case QPsdBorder::Center: area = ring; break;
        }
        const QPsdPatternFill *pf = border->patternFill();
        outputPatternPaint(u"border%1"_s.arg(i), pf->patternID(), pf->scale() / 100.0, pf->angle(),
                           pf->phase(), area, border->opacity(), false);
    }
    outputVectorMaskFeather(shape, element, imports);
    // A diamond gradient fill of a path is drawn natively under the shape
    outputDiamondPathFill(shapeIndex, element, imports);
    outputVectorMaskDensity(shape, element);
    if (!outputBrushStroke(shape, element, imports))
        return false;
    outputGradientStrokeEffects(shape, element, imports);
    return true;
}

// Photoshop softens the vector mask edge with a Gaussian of sigma = feather
// (QPsdView blurs the mask coverage with that sigma). The shape is the fill
// clipped to the mask, so blurring it blurs the mask edge; it goes into its
// own Item so that a density rectangle added later stays sharp.
void QPsdQmlExporterPlugin::outputVectorMaskFeather(const QPsdShapeLayerItem *shape, Element *element, ImportData *imports) const
{
    const double feather = shape->vectorMaskFeather();
    if (feather <= 0 || shape->vectorMask().type == QPsdAbstractLayerItem::PathInfo::None
        || element->children.isEmpty())
        return;
    if (effectMode() == Qt5Effects) {
        // No MultiEffect blur with Qt5Compat: the edge stays hard
        reportUnsupported(shape, u"vector mask feather"_s);
        return;
    }
    imports->insert("QtQuick.Effects");
    Element inner;
    inner.type = "Item";
    inner.properties.insert("anchors.fill", "parent");
    inner.children = element->children;
    element->children.clear();
    Element effect;
    effect.type = "MultiEffect";
    effect.properties.insert("blurEnabled", true);
    // blur is relative to blurMax (0..1). MultiEffect's blur radius falls
    // short of a Gaussian sigma by about 3x: measured against the soft edge
    // of mask/vector_mask_feather.psd's Image Data, 3 * feather gives the
    // same 10-90 % edge width
    const qreal blurExtent = 3.0 * feather * unitScale;
    const int blurMax = std::max(64, int(std::ceil(blurExtent)));
    effect.properties.insert("blurMax", blurMax);
    effect.properties.insert("blur", std::clamp(blurExtent / blurMax, 0.0, 1.0));
    inner.layers.append(effect);
    element->children.append(inner);
}

// Below full density Photoshop shows the fill outside the vector mask too,
// at (255 - density) / 255 across the whole canvas. The shape itself is the
// fill clipped to the mask at full strength, so a canvas-sized rectangle of
// the same colour at the outside opacity is placed underneath it.
void QPsdQmlExporterPlugin::outputVectorMaskDensity(const QPsdShapeLayerItem *shape, Element *element) const
{
    const quint8 density = shape->vectorMaskDensity();
    if (density >= 255 || shape->vectorMask().type == QPsdAbstractLayerItem::PathInfo::None)
        return;
    const QBrush brush = shape->brush();
    if (effectiveGradient(shape) || brush.style() != Qt::SolidPattern) {
        // Only solid fills are drawn outside the mask
        reportUnsupported(shape, u"vector mask density"_s);
        return;
    }
    QColor color = brush.color();
    color.setAlphaF(color.alphaF() * (255 - density) / 255.0);
    Element outside;
    outside.type = "Rectangle";
    outside.properties.insert("color", u"\"%1\""_s.arg(color.name(QColor::HexArgb)));
    // The layer's element sits at its rect; the canvas starts at -rect.topLeft()
    outputRect(QRectF(-shape->rect().topLeft(), QSizeF(canvasSize())), &outside);
    element->children.prepend(outside);
}

bool QPsdQmlExporterPlugin::outputShapeItem(const QModelIndex &shapeIndex, Element *element, ImportData *imports) const
{
    const QPsdShapeLayerItem *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    const auto path = shape->pathInfo();
    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::None: {
        // Fill layers (GdFl, SoCo without vector mask) cover the entire layer rect
        const QGradient *g = effectiveGradient(shape);
        if (g) {
            switch (g->type()) {
            case QGradient::LinearGradient: {
                const auto linear = reinterpret_cast<const QLinearGradient *>(g);
                const QTransform brushTransform = shape->brush().transform();
                const QPointF gradStart = brushTransform.map(linear->start());
                const QPointF gradEnd = brushTransform.map(linear->finalStop());
                const bool simpleVertical = qFuzzyCompare(gradStart.x(), gradEnd.x());
                const bool simpleHorizontal = qFuzzyCompare(gradStart.y(), gradEnd.y());

                if (simpleVertical || simpleHorizontal) {
                    // Gradient position 0=top/left, 1=bottom/right; invert if PSD direction is reversed
                    const bool reversed = simpleHorizontal
                        ? (gradStart.x() > gradEnd.x())
                        : (gradStart.y() > gradEnd.y());
                    Element gradient;
                    gradient.type = "gradient: Gradient";
                    if (simpleHorizontal)
                        gradient.properties.insert("orientation", "Gradient.Horizontal"_L1);
                    int _stopIdx = 0; for (const auto &stop : linear->stops()) {
                        Element stopElement;
                        stopElement.type = "GradientStop";
                        stopElement.properties.insert("position", reversed ? 1.0 - stop.first : stop.first);
                        stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                        gradient.children.append(stopElement);
                    }
                    element->type = "Rectangle";
                    if (!outputBase(shapeIndex, element, imports))
                        return false;
                    element->children.append(gradient);
                } else if (effectMode() == Qt5Effects) {
                    imports->insert("Qt5Compat.GraphicalEffects as GE");
                    Element effect;
                    effect.type = "GE.LinearGradient";
                    if (!outputBase(shapeIndex, &effect, imports))
                        return false;
                    effect.properties.insert("start", QPointF(gradStart.x() * horizontalScale, gradStart.y() * verticalScale));
                    effect.properties.insert("end", QPointF(gradEnd.x() * horizontalScale, gradEnd.y() * verticalScale));
                    Element effectGradient;
                    effectGradient.type = "gradient: Gradient";
                    int _stopIdx = 0; for (const auto &stop : linear->stops()) {
                        Element stopElement;
                        stopElement.type = "GradientStop";
                        stopElement.properties.insert("position", stop.first);
                        stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                        effectGradient.children.append(stopElement);
                    }
                    effect.children.append(effectGradient);
                    *element = effect;
                } else {
                    imports->insert("QtQuick.Shapes");
                    Element shapeElem;
                    shapeElem.type = "Shape";
                    if (!outputBase(shapeIndex, &shapeElem, imports))
                        return false;
                    Element shapePath;
                    shapePath.type = "ShapePath";
                    shapePath.properties.insert("strokeWidth", 0);
                    shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
                    Element fillGrad;
                    fillGrad.type = "fillGradient: LinearGradient";
                    fillGrad.properties.insert("x1", gradStart.x() * horizontalScale);
                    fillGrad.properties.insert("y1", gradStart.y() * verticalScale);
                    fillGrad.properties.insert("x2", gradEnd.x() * horizontalScale);
                    fillGrad.properties.insert("y2", gradEnd.y() * verticalScale);
                    int _stopIdx = 0; for (const auto &stop : linear->stops()) {
                        Element stopElement;
                        stopElement.type = "GradientStop";
                        stopElement.properties.insert("position", stop.first);
                        stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                        fillGrad.children.append(stopElement);
                    }
                    shapePath.children.append(fillGrad);
                    const QRect shapeRect = computeBaseRect(shapeIndex);
                    const qreal w = shapeRect.width() * horizontalScale;
                    const qreal h = shapeRect.height() * verticalScale;
                    Element startPath;
                    startPath.type = "PathMove";
                    startPath.properties.insert("x", 0);
                    startPath.properties.insert("y", 0);
                    shapePath.children.append(startPath);
                    Element line1; line1.type = "PathLine"; line1.properties.insert("x", w); line1.properties.insert("y", 0);
                    Element line2; line2.type = "PathLine"; line2.properties.insert("x", w); line2.properties.insert("y", h);
                    Element line3; line3.type = "PathLine"; line3.properties.insert("x", 0); line3.properties.insert("y", h);
                    Element line4; line4.type = "PathLine"; line4.properties.insert("x", 0); line4.properties.insert("y", 0);
                    shapePath.children.append(line1);
                    shapePath.children.append(line2);
                    shapePath.children.append(line3);
                    shapePath.children.append(line4);
                    shapeElem.children.append(shapePath);
                    *element = shapeElem;
                }
                break; }
            case QGradient::RadialGradient: {
                const auto radial = reinterpret_cast<const QRadialGradient *>(g);
                if (effectMode() == Qt5Effects) {
                    imports->insert("Qt5Compat.GraphicalEffects as GE");
                    Element effect;
                    effect.type = "GE.RadialGradient";
                    if (!outputBase(shapeIndex, &effect, imports))
                        return false;
                    const QRect shapeRect = computeBaseRect(shapeIndex);
                    const qreal elemW = shapeRect.width() * horizontalScale;
                    const qreal elemH = shapeRect.height() * verticalScale;
                    effect.properties.insert("horizontalOffset", radial->center().x() * horizontalScale - elemW / 2);
                    effect.properties.insert("verticalOffset", radial->center().y() * verticalScale - elemH / 2);
                    effect.properties.insert("horizontalRadius", radial->radius() * horizontalScale);
                    effect.properties.insert("verticalRadius", radial->radius() * verticalScale);
                    Element gradient;
                    gradient.type = "gradient: Gradient";
                    int _stopIdx = 0; for (const auto &stop : radial->stops()) {
                        Element stopElement;
                        stopElement.type = "GradientStop";
                        stopElement.properties.insert("position", stop.first);
                        stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                        gradient.children.append(stopElement);
                    }
                    effect.children.append(gradient);
                    *element = effect;
                } else {
                    imports->insert("QtQuick.Shapes");
                    Element shapeElem;
                    shapeElem.type = "Shape";
                    if (!outputBase(shapeIndex, &shapeElem, imports))
                        return false;
                    Element shapePath;
                    shapePath.type = "ShapePath";
                    shapePath.properties.insert("strokeWidth", 0);
                    shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
                    Element fillGrad;
                    fillGrad.type = "fillGradient: RadialGradient";
                    fillGrad.properties.insert("centerX", radial->center().x() * horizontalScale);
                    fillGrad.properties.insert("centerY", radial->center().y() * verticalScale);
                    fillGrad.properties.insert("centerRadius", radial->radius() * std::max(horizontalScale, verticalScale));
                    fillGrad.properties.insert("focalX", radial->focalPoint().x() * horizontalScale);
                    fillGrad.properties.insert("focalY", radial->focalPoint().y() * verticalScale);
                    fillGrad.properties.insert("focalRadius", radial->focalRadius() * std::max(horizontalScale, verticalScale));
                    int _stopIdx = 0; for (const auto &stop : radial->stops()) {
                        Element stopElement;
                        stopElement.type = "GradientStop";
                        stopElement.properties.insert("position", stop.first);
                        stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                        fillGrad.children.append(stopElement);
                    }
                    shapePath.children.append(fillGrad);
                    const QRect shapeRect = computeBaseRect(shapeIndex);
                    const qreal w = shapeRect.width() * horizontalScale;
                    const qreal h = shapeRect.height() * verticalScale;
                    Element startPath;
                    startPath.type = "PathMove";
                    startPath.properties.insert("x", 0);
                    startPath.properties.insert("y", 0);
                    shapePath.children.append(startPath);
                    Element line1; line1.type = "PathLine"; line1.properties.insert("x", w); line1.properties.insert("y", 0);
                    Element line2; line2.type = "PathLine"; line2.properties.insert("x", w); line2.properties.insert("y", h);
                    Element line3; line3.type = "PathLine"; line3.properties.insert("x", 0); line3.properties.insert("y", h);
                    Element line4; line4.type = "PathLine"; line4.properties.insert("x", 0); line4.properties.insert("y", 0);
                    shapePath.children.append(line1);
                    shapePath.children.append(line2);
                    shapePath.children.append(line3);
                    shapePath.children.append(line4);
                    shapeElem.children.append(shapePath);
                    *element = shapeElem;
                }
                break; }
            case QGradient::ConicalGradient: {
                const auto conical = reinterpret_cast<const QConicalGradient *>(g);
                imports->insert("QtQuick.Shapes");
                Element shapeElem;
                shapeElem.type = "Shape";
                if (!outputBase(shapeIndex, &shapeElem, imports))
                    return false;
                Element shapePath;
                shapePath.type = "ShapePath";
                shapePath.properties.insert("strokeWidth", 0);
                shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
                Element fillGrad;
                fillGrad.type = "fillGradient: ConicalGradient";
                fillGrad.properties.insert("centerX", conical->center().x() * horizontalScale);
                fillGrad.properties.insert("centerY", conical->center().y() * verticalScale);
                fillGrad.properties.insert("angle", conical->angle());
                int _stopIdx = 0; for (const auto &stop : conical->stops()) {
                    Element stopElement;
                    stopElement.type = "GradientStop";
                    stopElement.properties.insert("position", stop.first);
                    stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                    fillGrad.children.append(stopElement);
                }
                shapePath.children.append(fillGrad);
                const QRect shapeRect = computeBaseRect(shapeIndex);
                const qreal w = shapeRect.width() * horizontalScale;
                const qreal h = shapeRect.height() * verticalScale;
                Element startPath;
                startPath.type = "PathMove";
                startPath.properties.insert("x", 0);
                startPath.properties.insert("y", 0);
                shapePath.children.append(startPath);
                Element line1; line1.type = "PathLine"; line1.properties.insert("x", w); line1.properties.insert("y", 0);
                Element line2; line2.type = "PathLine"; line2.properties.insert("x", w); line2.properties.insert("y", h);
                Element line3; line3.type = "PathLine"; line3.properties.insert("x", 0); line3.properties.insert("y", h);
                Element line4; line4.type = "PathLine"; line4.properties.insert("x", 0); line4.properties.insert("y", 0);
                shapePath.children.append(line1);
                shapePath.children.append(line2);
                shapePath.children.append(line3);
                shapePath.children.append(line4);
                shapeElem.children.append(shapePath);
                *element = shapeElem;
                break; }
            default:
                // A gradient kind Qt Quick has no gradient for: the fill
                // layer stays an empty item, its fill is left out
                reportUnsupported(shape, u"gradient fill"_s);
                element->type = "Item";
                if (!outputBase(shapeIndex, element, imports))
                    return false;
                break;
            }
        } else if (shape->patternFill() || !shape->vscgPatternId().isEmpty()) {
            // Pattern fill — render to image
            auto *guiModel = static_cast<const QPsdExporterTreeItemModel *>(model())->guiLayerTreeItemModel();
            const auto *pf = shape->patternFill();
            const QString patternId = pf ? pf->patternID() : shape->vscgPatternId();
            QImage patternImage = guiModel ? guiModel->patternImage(patternId) : QImage();
            if (!patternImage.isNull()) {
                const qreal sc = pf ? pf->scale() / 100.0 : shape->vscgPatternScale();
                if (sc != 1.0 && sc > 0) {
                    patternImage = patternImage.scaled(
                        qRound(patternImage.width() * sc),
                        qRound(patternImage.height() * sc),
                        Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                }
                QBrush brush(patternImage);
                // Photoshop anchors the tiling at the document origin and
                // turns it counterclockwise by the angle, as QPsdView does.
                const QPointF origin = -QPointF(shape->rect().topLeft());
                const QTransform transform = pf
                        ? pf->brushTransform(origin)
                        : QPsdPatternFill::brushTransform(shape->vscgPatternAngle(), QPointF(), origin);
                if (!transform.isIdentity())
                    brush.setTransform(transform);

                const QRect shapeRect = computeBaseRect(shapeIndex);
                QImage rendered(shapeRect.size(), QImage::Format_ARGB32);
                rendered.fill(Qt::transparent);
                QPainter painter(&rendered);
                painter.setPen(Qt::NoPen);
                painter.setBrush(brush);
                painter.drawRect(rendered.rect());
                painter.end();

                const QString name = imageStore.save(imageFileName(shape->name(), "PNG"_L1), rendered, "PNG");
                if (!name.isEmpty()) {
                    element->type = "Image";
                    if (!outputBase(shapeIndex, element, imports))
                        return false;
                    element->properties.insert("source", u"\"images/%1\""_s.arg(name));
                    element->properties.insert("fillMode", "Image.PreserveAspectFit");
                }
            }
        } else if (shape->brush().style() == Qt::TexturePattern) {
            // Sampled fill without a QGradient equivalent (a diamond
            // gradient): drawn by a ShaderEffect covering the layer
            // (drawsDiamondFill()); otherwise the fill layer stays an empty
            // item, its fill is left out (reportUnsupportedFills())
            element->type = "Item";
            if (!outputBase(shapeIndex, element, imports))
                return false;
            if (drawsDiamondFill(shape)) {
                Element effect;
                if (diamondFillEffect(shape, computeBaseRect(shapeIndex).size(), false, &effect)) {
                    effect.properties.insert("anchors.fill", "parent");
                    element->children.append(effect);
                }
            }
        } else if (shape->brush() != Qt::NoBrush) {
            element->type = "Rectangle";
            if (!outputBase(shapeIndex, element, imports))
                return false;
            element->properties.insert("color", colorOrBinding(shape, u"fill"_s, shape->brush().color(), imports));
        }
        break; }
    case QPsdAbstractLayerItem::PathInfo::Rectangle: {
        bool filled = isFilledRect(path, shape);
        if (!filled) {
            element->type = "Item";
            if (!outputBase(shapeIndex, element, imports))
                return false;
        }

        const QGradient *g = effectiveGradient(shape);
        if (g) {
            switch (g->type()) {
            case QGradient::LinearGradient: {
                const auto linear = reinterpret_cast<const QLinearGradient *>(g);
                const QTransform brushTransform = shape->brush().transform();
                const QPointF gradStart = brushTransform.map(linear->start());
                const QPointF gradEnd = brushTransform.map(linear->finalStop());
                const bool simpleVertical = qFuzzyCompare(gradStart.x(), gradEnd.x());
                const bool simpleHorizontal = qFuzzyCompare(gradStart.y(), gradEnd.y());

                if (simpleVertical || simpleHorizontal) {
                    const bool reversed = simpleHorizontal
                        ? (gradStart.x() > gradEnd.x())
                        : (gradStart.y() > gradEnd.y());
                    Element gradient;
                    gradient.type = "gradient: Gradient";
                    if (simpleHorizontal)
                        gradient.properties.insert("orientation", "Gradient.Horizontal"_L1);
                    int _stopIdx = 0; for (const auto &stop : linear->stops()) {
                        Element stopElement;
                        stopElement.type = "GradientStop";
                        stopElement.properties.insert("position", reversed ? 1.0 - stop.first : stop.first);
                        stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                        gradient.children.append(stopElement);
                    }
                    element->type = "Rectangle";
                    element->children.append(gradient);
                } else if (effectMode() == Qt5Effects) {
                    imports->insert("Qt5Compat.GraphicalEffects as GE");
                    Element effect;
                    effect.type = "GE.LinearGradient";
                    if (filled) {
                        if (!outputBase(shapeIndex, &effect, imports))
                            return false;
                    } else {
                        outputRect(path.rect, &effect);
                    }
                    effect.properties.insert("start", QPointF(gradStart.x() * horizontalScale, gradStart.y() * verticalScale));
                    effect.properties.insert("end", QPointF(gradEnd.x() * horizontalScale, gradEnd.y() * verticalScale));
                    Element effectGradient;
                    effectGradient.type = "gradient: Gradient";
                    int _stopIdx = 0; for (const auto &stop : linear->stops()) {
                        Element stopElement;
                        stopElement.type = "GradientStop";
                        stopElement.properties.insert("position", stop.first);
                        stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                        effectGradient.children.append(stopElement);
                    }
                    effect.children.append(effectGradient);
                    if (filled)
                        *element = effect;
                    else
                        element->children.prepend(effect);
                } else {
                    imports->insert("QtQuick.Shapes");
                    Element shapeElem;
                    shapeElem.type = "Shape";
                    if (filled) {
                        if (!outputBase(shapeIndex, &shapeElem, imports))
                            return false;
                    } else {
                        outputRect(path.rect, &shapeElem);
                    }
                    Element shapePath;
                    shapePath.type = "ShapePath";
                    shapePath.properties.insert("strokeWidth", 0);
                    shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
                    Element fillGrad;
                    fillGrad.type = "fillGradient: LinearGradient";
                    fillGrad.properties.insert("x1", gradStart.x() * horizontalScale);
                    fillGrad.properties.insert("y1", gradStart.y() * verticalScale);
                    fillGrad.properties.insert("x2", gradEnd.x() * horizontalScale);
                    fillGrad.properties.insert("y2", gradEnd.y() * verticalScale);
                    int _stopIdx = 0; for (const auto &stop : linear->stops()) {
                        Element stopElement;
                        stopElement.type = "GradientStop";
                        stopElement.properties.insert("position", stop.first);
                        stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                        fillGrad.children.append(stopElement);
                    }
                    shapePath.children.append(fillGrad);
                    // Rectangle path for the shape
                    const qreal w = path.rect.width() * horizontalScale;
                    const qreal h = path.rect.height() * verticalScale;
                    Element startPath;
                    startPath.type = "PathMove";
                    startPath.properties.insert("x", 0);
                    startPath.properties.insert("y", 0);
                    shapePath.children.append(startPath);
                    Element line1; line1.type = "PathLine"; line1.properties.insert("x", w); line1.properties.insert("y", 0);
                    Element line2; line2.type = "PathLine"; line2.properties.insert("x", w); line2.properties.insert("y", h);
                    Element line3; line3.type = "PathLine"; line3.properties.insert("x", 0); line3.properties.insert("y", h);
                    Element line4; line4.type = "PathLine"; line4.properties.insert("x", 0); line4.properties.insert("y", 0);
                    shapePath.children.append(line1);
                    shapePath.children.append(line2);
                    shapePath.children.append(line3);
                    shapePath.children.append(line4);
                    shapeElem.children.append(shapePath);
                    if (filled)
                        *element = shapeElem;
                    else
                        element->children.prepend(shapeElem);
                }

                break; }
            case QGradient::RadialGradient: {
                const auto radial = reinterpret_cast<const QRadialGradient *>(g);
                if (effectMode() == Qt5Effects) {
                    imports->insert("Qt5Compat.GraphicalEffects as GE");
                    Element effect;
                    effect.type = "GE.RadialGradient";
                    if (filled) {
                        if (!outputBase(shapeIndex, &effect, imports))
                            return false;
                    } else {
                        outputRect(path.rect, &effect);
                    }
                    const qreal elemW = path.rect.width() * horizontalScale;
                    const qreal elemH = path.rect.height() * verticalScale;
                    effect.properties.insert("horizontalOffset", radial->center().x() * horizontalScale - elemW / 2);
                    effect.properties.insert("verticalOffset", radial->center().y() * verticalScale - elemH / 2);
                    effect.properties.insert("horizontalRadius", radial->radius() * horizontalScale);
                    effect.properties.insert("verticalRadius", radial->radius() * verticalScale);
                    Element gradient;
                    gradient.type = "gradient: Gradient";
                    int _stopIdx = 0; for (const auto &stop : radial->stops()) {
                        Element stopElement;
                        stopElement.type = "GradientStop";
                        stopElement.properties.insert("position", stop.first);
                        stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                        gradient.children.append(stopElement);
                    }
                    effect.children.append(gradient);
                    if (filled)
                        *element = effect;
                    else
                        element->children.prepend(effect);
                } else {
                    imports->insert("QtQuick.Shapes");
                    Element shapeElem;
                    shapeElem.type = "Shape";
                    if (filled) {
                        if (!outputBase(shapeIndex, &shapeElem, imports))
                            return false;
                    } else {
                        outputRect(path.rect, &shapeElem);
                    }
                    Element shapePath;
                    shapePath.type = "ShapePath";
                    shapePath.properties.insert("strokeWidth", 0);
                    shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
                    Element fillGrad;
                    fillGrad.type = "fillGradient: RadialGradient";
                    fillGrad.properties.insert("centerX", radial->center().x() * horizontalScale);
                    fillGrad.properties.insert("centerY", radial->center().y() * verticalScale);
                    fillGrad.properties.insert("centerRadius", radial->radius() * std::max(horizontalScale, verticalScale));
                    fillGrad.properties.insert("focalX", radial->focalPoint().x() * horizontalScale);
                    fillGrad.properties.insert("focalY", radial->focalPoint().y() * verticalScale);
                    fillGrad.properties.insert("focalRadius", radial->focalRadius() * std::max(horizontalScale, verticalScale));
                    int _stopIdx = 0; for (const auto &stop : radial->stops()) {
                        Element stopElement;
                        stopElement.type = "GradientStop";
                        stopElement.properties.insert("position", stop.first);
                        stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                        fillGrad.children.append(stopElement);
                    }
                    shapePath.children.append(fillGrad);
                    // Rectangle path for the shape
                    const qreal w = path.rect.width() * horizontalScale;
                    const qreal h = path.rect.height() * verticalScale;
                    Element startPath;
                    startPath.type = "PathMove";
                    startPath.properties.insert("x", 0);
                    startPath.properties.insert("y", 0);
                    shapePath.children.append(startPath);
                    Element line1; line1.type = "PathLine"; line1.properties.insert("x", w); line1.properties.insert("y", 0);
                    Element line2; line2.type = "PathLine"; line2.properties.insert("x", w); line2.properties.insert("y", h);
                    Element line3; line3.type = "PathLine"; line3.properties.insert("x", 0); line3.properties.insert("y", h);
                    Element line4; line4.type = "PathLine"; line4.properties.insert("x", 0); line4.properties.insert("y", 0);
                    shapePath.children.append(line1);
                    shapePath.children.append(line2);
                    shapePath.children.append(line3);
                    shapePath.children.append(line4);
                    shapeElem.children.append(shapePath);
                    if (filled)
                        *element = shapeElem;
                    else
                        element->children.prepend(shapeElem);
                }
                break; }
            case QGradient::ConicalGradient: {
                const auto conical = reinterpret_cast<const QConicalGradient *>(g);
                imports->insert("QtQuick.Shapes");
                Element shapeElem;
                shapeElem.type = "Shape";
                if (filled) {
                    if (!outputBase(shapeIndex, &shapeElem, imports))
                        return false;
                } else {
                    outputRect(path.rect, &shapeElem);
                }
                Element shapePath;
                shapePath.type = "ShapePath";
                shapePath.properties.insert("strokeWidth", 0);
                shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
                Element fillGrad;
                fillGrad.type = "fillGradient: ConicalGradient";
                fillGrad.properties.insert("centerX", conical->center().x() * horizontalScale);
                fillGrad.properties.insert("centerY", conical->center().y() * verticalScale);
                fillGrad.properties.insert("angle", conical->angle());
                int _stopIdx = 0; for (const auto &stop : conical->stops()) {
                    Element stopElement;
                    stopElement.type = "GradientStop";
                    stopElement.properties.insert("position", stop.first);
                    stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                    fillGrad.children.append(stopElement);
                }
                shapePath.children.append(fillGrad);
                const qreal w = path.rect.width() * horizontalScale;
                const qreal h = path.rect.height() * verticalScale;
                Element startPath;
                startPath.type = "PathMove";
                startPath.properties.insert("x", 0);
                startPath.properties.insert("y", 0);
                shapePath.children.append(startPath);
                Element line1; line1.type = "PathLine"; line1.properties.insert("x", w); line1.properties.insert("y", 0);
                Element line2; line2.type = "PathLine"; line2.properties.insert("x", w); line2.properties.insert("y", h);
                Element line3; line3.type = "PathLine"; line3.properties.insert("x", 0); line3.properties.insert("y", h);
                Element line4; line4.type = "PathLine"; line4.properties.insert("x", 0); line4.properties.insert("y", 0);
                shapePath.children.append(line1);
                shapePath.children.append(line2);
                shapePath.children.append(line3);
                shapePath.children.append(line4);
                shapeElem.children.append(shapePath);
                if (filled)
                    *element = shapeElem;
                else
                    element->children.prepend(shapeElem);
                break; }
            default:
                // A gradient kind Qt Quick has no gradient for: left out
                reportUnsupported(shape, u"gradient fill"_s);
                break;
            }
        } else {
            const QPen pen = quickStrokePen(shape);
            bool needsShapePath = pen.style() != Qt::NoPen
                && (pen.style() != Qt::SolidLine || pen.brush().gradient());
            if (needsShapePath) {
                // Dashed or gradient stroke: use Shape+ShapePath (Rectangle.border can't do these)
                imports->insert("QtQuick.Shapes");
                Element shapeElem;
                shapeElem.type = "Shape";
                qreal dw = quickStrokeWidth(pen, unitScale);
                QRectF strokeRect = adjustRectForStroke(path.rect, shape->strokeAlignment(), dw);
                if (filled) {
                    if (!outputBase(shapeIndex, &shapeElem, imports))
                        return false;
                } else {
                    outputRect(strokeRect, &shapeElem);
                }
                Element shapePath;
                shapePath.type = "ShapePath";
                shapePath.properties.insert("strokeWidth", dw);
                if (pen.brush().gradient()) {
                    const auto stops = pen.brush().gradient()->stops();
                    if (!stops.isEmpty())
                        shapePath.properties.insert("strokeColor", u"\"%1\""_s.arg(stops.first().second.name(QColor::HexArgb)));
                    else
                        shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
                } else {
                    shapePath.properties.insert("strokeColor", colorOrBinding(shape, u"stroke"_s, pen.color(), imports));
                }
                if (!pen.dashPattern().isEmpty() && pen.style() != Qt::SolidLine) {
                    QStringList dashValues;
                    for (qreal d : pen.dashPattern())
                        dashValues.append(QString::number(d));
                    shapePath.properties.insert("dashPattern", u"[%1]"_s.arg(dashValues.join(u", "_s)));
                }
                if (pen.capStyle() == Qt::RoundCap)
                    shapePath.properties.insert("capStyle", u"ShapePath.RoundCap"_s);
                else if (pen.capStyle() == Qt::SquareCap)
                    shapePath.properties.insert("capStyle", u"ShapePath.SquareCap"_s);
                if (pen.joinStyle() == Qt::RoundJoin)
                    shapePath.properties.insert("joinStyle", u"ShapePath.RoundJoin"_s);
                else if (pen.joinStyle() == Qt::BevelJoin)
                    shapePath.properties.insert("joinStyle", u"ShapePath.BevelJoin"_s);
                if (shape->brush() != Qt::NoBrush && !hasDiamondTextureFill(shape))
                    shapePath.properties.insert("fillColor", colorOrBinding(shape, u"fill"_s, shape->brush().color(), imports));
                else
                    shapePath.properties.insert("fillColor", u"\"transparent\""_s);
                const qreal w = strokeRect.width() * horizontalScale;
                const qreal h = strokeRect.height() * verticalScale;
                Element startPath; startPath.type = "PathMove";
                startPath.properties.insert("x", 0); startPath.properties.insert("y", 0);
                shapePath.children.append(startPath);
                Element line1; line1.type = "PathLine"; line1.properties.insert("x", w); line1.properties.insert("y", 0);
                Element line2; line2.type = "PathLine"; line2.properties.insert("x", w); line2.properties.insert("y", h);
                Element line3; line3.type = "PathLine"; line3.properties.insert("x", 0); line3.properties.insert("y", h);
                Element line4; line4.type = "PathLine"; line4.properties.insert("x", 0); line4.properties.insert("y", 0);
                shapePath.children.append(line1);
                shapePath.children.append(line2);
                shapePath.children.append(line3);
                shapePath.children.append(line4);
                shapeElem.children.append(shapePath);
                if (filled)
                    *element = shapeElem;
                else
                    element->children.prepend(shapeElem);
            } else {
                Element rectElement;
                rectElement.type = "Rectangle";
                if (filled) {
                    if (!outputBase(shapeIndex, &rectElement, imports))
                        return false;
                } else {
                    outputRect(path.rect, &rectElement);
                }
                if (pen.style() != Qt::NoPen && supportsRectangleBorder()) {
                    qreal dw = quickStrokeWidth(pen, unitScale);
                    outputRect(adjustRectForStroke(path.rect, shape->strokeAlignment(), dw), &rectElement);
                    rectElement.properties.insert("border.width", dw);
                    rectElement.properties.insert("border.color", u"\"%1\""_s.arg(pen.color().name(QColor::HexArgb)));
                }
                if (shape->brush() != Qt::NoBrush && !hasDiamondTextureFill(shape))
                    rectElement.properties.insert("color", colorOrBinding(shape, u"fill"_s, shape->brush().color(), imports));
                else
                    rectElement.properties.insert("color", "\"transparent\"");
                if (filled)
                    *element = rectElement;
                else
                    element->children.append(rectElement);
            }
        }
        break; }
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: {
        // Ellipse detection: if radius > half the smaller dimension and non-square,
        // QML Rectangle+radius produces a stadium shape. Use Shape+PathAngleArc instead.
        {
            // No qFuzzyCompare() here, which is too strict to test visual distinction.
            constexpr qreal epsilon = 0.1;
            const qreal minDim = qMin(path.rect.width(), path.rect.height());
            if (path.radius * 2 > minDim + epsilon
                && qAbs(path.rect.width() - path.rect.height()) > epsilon) {
                imports->insert("QtQuick.Shapes");
                element->type = "Shape";
                if (!outputBase(shapeIndex, element, imports))
                    return false;
                Element shapePath;
                shapePath.type = "ShapePath";
                // Fill
                const QGradient *eg = effectiveGradient(shape);
                if (eg) {
                    // TODO: gradient fill for ellipses
                    shapePath.properties.insert("fillColor", colorOrBinding(shape, u"fill"_s, shape->brush().color(), imports));
                } else if (hasDiamondTextureFill(shape) || hasPatternPathFill(shape)) {
                    // Left out (reportUnsupportedFills())
                    shapePath.properties.insert("fillColor", u"\"transparent\""_s);
                } else if (shape->brush() != Qt::NoBrush) {
                    shapePath.properties.insert("fillColor", colorOrBinding(shape, u"fill"_s, shape->brush().color(), imports));
                }
                // Stroke
                const QPen pen = quickStrokePen(shape);
                if (pen.style() == Qt::NoPen) {
                    shapePath.properties.insert("strokeWidth", 0);
                    shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
                } else {
                    shapePath.properties.insert("strokeWidth", pen.widthF() * unitScale);
                    shapePath.properties.insert("strokeColor", colorOrBinding(shape, u"stroke"_s, pen.color(), imports));
                }
                // Ellipse arc
                const qreal cx = path.rect.center().x() * horizontalScale;
                const qreal cy = path.rect.center().y() * verticalScale;
                const qreal rx = path.rect.width() * horizontalScale / 2.0;
                const qreal ry = path.rect.height() * verticalScale / 2.0;
                Element arc;
                arc.type = "PathAngleArc";
                arc.properties.insert("centerX", cx);
                arc.properties.insert("centerY", cy);
                arc.properties.insert("radiusX", rx);
                arc.properties.insert("radiusY", ry);
                arc.properties.insert("startAngle", 0);
                arc.properties.insert("sweepAngle", 360);
                shapePath.children.append(arc);
                element->children.append(shapePath);
                return true;
            }
        }
        bool filled = isFilledRect(path, shape);
        bool gradientHandled = false;
        Element rectElement;
        rectElement.type = "Rectangle";
        if (filled) {
            if (!outputBase(shapeIndex, &rectElement, imports))
                return false;
        } else {
            element->type = "Item";
            if (!outputBase(shapeIndex, element, imports))
                return false;
            outputRect(path.rect, &rectElement);
        }
        rectElement.properties.insert("radius", path.radius * unitScale);

        const QGradient *g = effectiveGradient(shape);
        if (g) {
            switch (g->type()) {
            case QGradient::LinearGradient: {
                const auto linear = reinterpret_cast<const QLinearGradient *>(g);
                const QTransform brushTransform = shape->brush().transform();
                const QPointF gradStart = brushTransform.map(linear->start());
                const QPointF gradEnd = brushTransform.map(linear->finalStop());
                bool simpleVertical = qFuzzyCompare(gradStart.x(), gradEnd.x());
                Element gradient;
                gradient.type = "gradient: Gradient";
                int _stopIdx = 0; for (const auto &stop : linear->stops()) {
                    Element stopElement;
                    stopElement.type = "GradientStop";
                    stopElement.properties.insert("position", stop.first);
                    stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                    gradient.children.append(stopElement);
                }

                if (simpleVertical) {
                    rectElement.children.append(gradient);
                } else if (effectMode() == Qt5Effects) {
                    imports->insert("Qt5Compat.GraphicalEffects as GE");
                    Element effect;
                    effect.type = "GE.LinearGradient";
                    if (filled) {
                        if (!outputBase(shapeIndex, &effect, imports))
                            return false;
                    } else {
                        outputRect(path.rect, &effect);
                    }
                    effect.properties.insert("start", QPointF(gradStart.x() * horizontalScale, gradStart.y() * verticalScale));
                    effect.properties.insert("end", QPointF(gradEnd.x() * horizontalScale, gradEnd.y() * verticalScale));
                    effect.children.append(gradient);
                    rectElement.layers.append(effect);
                } else {
                    imports->insert("QtQuick.Shapes");
                    const qreal w = path.rect.width() * horizontalScale;
                    const qreal h = path.rect.height() * verticalScale;
                    const qreal r = path.radius * unitScale;
                    Element shapeElem;
                    shapeElem.type = "Shape";
                    if (filled) {
                        if (!outputBase(shapeIndex, &shapeElem, imports))
                            return false;
                    } else {
                        outputRect(path.rect, &shapeElem);
                    }
                    Element shapePath;
                    shapePath.type = "ShapePath";
                    shapePath.properties.insert("strokeWidth", 0);
                    shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
                    Element fillGrad;
                    fillGrad.type = "fillGradient: LinearGradient";
                    fillGrad.properties.insert("x1", gradStart.x() * horizontalScale);
                    fillGrad.properties.insert("y1", gradStart.y() * verticalScale);
                    fillGrad.properties.insert("x2", gradEnd.x() * horizontalScale);
                    fillGrad.properties.insert("y2", gradEnd.y() * verticalScale);
                    int _stopIdx = 0; for (const auto &stop : linear->stops()) {
                        Element stopElement;
                        stopElement.type = "GradientStop";
                        stopElement.properties.insert("position", stop.first);
                        stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                        fillGrad.children.append(stopElement);
                    }
                    shapePath.children.append(fillGrad);
                    Element svgPath;
                    svgPath.type = "PathSvg";
                    svgPath.properties.insert("path", u"\"M %1 0 L %2 0 Q %3 0 %3 %4 L %3 %5 Q %3 %6 %2 %6 L %1 %6 Q 0 %6 0 %5 L 0 %4 Q 0 0 %1 0 Z\""_s
                        .arg(r).arg(w - r).arg(w).arg(r).arg(h - r).arg(h));
                    shapePath.children.append(svgPath);
                    shapeElem.children.append(shapePath);
                    if (filled)
                        *element = shapeElem;
                    else
                        element->children.prepend(shapeElem);
                    gradientHandled = true;
                }

                break; }
            case QGradient::RadialGradient: {
                const auto radial = reinterpret_cast<const QRadialGradient *>(g);
                if (effectMode() == Qt5Effects) {
                    imports->insert("Qt5Compat.GraphicalEffects as GE");
                    Element effect;
                    effect.type = "GE.RadialGradient";
                    if (filled) {
                        if (!outputBase(shapeIndex, &effect, imports))
                            return false;
                    } else {
                        outputRect(path.rect, &effect);
                    }
                    const qreal elemW = path.rect.width() * horizontalScale;
                    const qreal elemH = path.rect.height() * verticalScale;
                    effect.properties.insert("horizontalOffset", radial->center().x() * horizontalScale - elemW / 2);
                    effect.properties.insert("verticalOffset", radial->center().y() * verticalScale - elemH / 2);
                    effect.properties.insert("horizontalRadius", radial->radius() * horizontalScale);
                    effect.properties.insert("verticalRadius", radial->radius() * verticalScale);
                    Element gradient;
                    gradient.type = "gradient: Gradient";
                    int _stopIdx = 0; for (const auto &stop : radial->stops()) {
                        Element stopElement;
                        stopElement.type = "GradientStop";
                        stopElement.properties.insert("position", stop.first);
                        stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                        gradient.children.append(stopElement);
                    }
                    effect.children.append(gradient);
                    rectElement.layers.append(effect);
                } else {
                    imports->insert("QtQuick.Shapes");
                    const qreal w = path.rect.width() * horizontalScale;
                    const qreal h = path.rect.height() * verticalScale;
                    const qreal r = path.radius * unitScale;
                    Element shapeElem;
                    shapeElem.type = "Shape";
                    if (filled) {
                        if (!outputBase(shapeIndex, &shapeElem, imports))
                            return false;
                    } else {
                        outputRect(path.rect, &shapeElem);
                    }
                    Element shapePath;
                    shapePath.type = "ShapePath";
                    shapePath.properties.insert("strokeWidth", 0);
                    shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
                    Element fillGrad;
                    fillGrad.type = "fillGradient: RadialGradient";
                    fillGrad.properties.insert("centerX", radial->center().x() * horizontalScale);
                    fillGrad.properties.insert("centerY", radial->center().y() * verticalScale);
                    fillGrad.properties.insert("centerRadius", radial->radius() * std::max(horizontalScale, verticalScale));
                    fillGrad.properties.insert("focalX", radial->focalPoint().x() * horizontalScale);
                    fillGrad.properties.insert("focalY", radial->focalPoint().y() * verticalScale);
                    fillGrad.properties.insert("focalRadius", radial->focalRadius() * std::max(horizontalScale, verticalScale));
                    int _stopIdx = 0; for (const auto &stop : radial->stops()) {
                        Element stopElement;
                        stopElement.type = "GradientStop";
                        stopElement.properties.insert("position", stop.first);
                        stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                        fillGrad.children.append(stopElement);
                    }
                    shapePath.children.append(fillGrad);
                    Element svgPath;
                    svgPath.type = "PathSvg";
                    svgPath.properties.insert("path", u"\"M %1 0 L %2 0 Q %3 0 %3 %4 L %3 %5 Q %3 %6 %2 %6 L %1 %6 Q 0 %6 0 %5 L 0 %4 Q 0 0 %1 0 Z\""_s
                        .arg(r).arg(w - r).arg(w).arg(r).arg(h - r).arg(h));
                    shapePath.children.append(svgPath);
                    shapeElem.children.append(shapePath);
                    if (filled)
                        *element = shapeElem;
                    else
                        element->children.prepend(shapeElem);
                    gradientHandled = true;
                }
                break; }
            case QGradient::ConicalGradient: {
                const auto conical = reinterpret_cast<const QConicalGradient *>(g);
                imports->insert("QtQuick.Shapes");
                const qreal w = path.rect.width() * horizontalScale;
                const qreal h = path.rect.height() * verticalScale;
                const qreal r = path.radius * unitScale;
                Element shapeElem;
                shapeElem.type = "Shape";
                if (filled) {
                    if (!outputBase(shapeIndex, &shapeElem, imports))
                        return false;
                } else {
                    element->type = "Item";
                    if (!outputBase(shapeIndex, element, imports))
                        return false;
                    outputRect(path.rect, &shapeElem);
                }
                Element shapePath;
                shapePath.type = "ShapePath";
                shapePath.properties.insert("strokeWidth", 0);
                shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
                Element fillGrad;
                fillGrad.type = "fillGradient: ConicalGradient";
                fillGrad.properties.insert("centerX", conical->center().x() * horizontalScale);
                fillGrad.properties.insert("centerY", conical->center().y() * verticalScale);
                fillGrad.properties.insert("angle", conical->angle());
                int _stopIdx = 0; for (const auto &stop : conical->stops()) {
                    Element stopElement;
                    stopElement.type = "GradientStop";
                    stopElement.properties.insert("position", stop.first);
                    stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                    fillGrad.children.append(stopElement);
                }
                shapePath.children.append(fillGrad);
                Element svgPath;
                svgPath.type = "PathSvg";
                svgPath.properties.insert("path", u"\"M %1 0 L %2 0 Q %3 0 %3 %4 L %3 %5 Q %3 %6 %2 %6 L %1 %6 Q 0 %6 0 %5 L 0 %4 Q 0 0 %1 0 Z\""_s
                    .arg(r).arg(w - r).arg(w).arg(r).arg(h - r).arg(h));
                shapePath.children.append(svgPath);
                shapeElem.children.append(shapePath);
                if (filled)
                    *element = shapeElem;
                else
                    element->children.prepend(shapeElem);
                gradientHandled = true;
                break; }
            default:
                // A gradient kind Qt Quick has no gradient for: left out
                reportUnsupported(shape, u"gradient fill"_s);
                break;
            }
        } else {
            const QPen pen = quickStrokePen(shape);
            bool needsShapePath = pen.style() != Qt::NoPen
                && (pen.style() != Qt::SolidLine || pen.brush().gradient());
            if (needsShapePath) {
                // Dashed or gradient stroke: use Shape+ShapePath (Rectangle.border can't do these)
                imports->insert("QtQuick.Shapes");
                qreal dw = quickStrokeWidth(pen, unitScale);
                QRectF strokeRect = adjustRectForStroke(path.rect, shape->strokeAlignment(), dw);
                const qreal w = strokeRect.width() * horizontalScale;
                const qreal h = strokeRect.height() * verticalScale;
                const qreal r = path.radius * unitScale;
                Element shapeElem;
                shapeElem.type = "Shape";
                if (filled) {
                    if (!outputBase(shapeIndex, &shapeElem, imports))
                        return false;
                } else {
                    outputRect(strokeRect, &shapeElem);
                }
                Element shapePath;
                shapePath.type = "ShapePath";
                shapePath.properties.insert("strokeWidth", dw);
                if (pen.brush().gradient()) {
                    const auto stops = pen.brush().gradient()->stops();
                    if (!stops.isEmpty())
                        shapePath.properties.insert("strokeColor", u"\"%1\""_s.arg(stops.first().second.name(QColor::HexArgb)));
                    else
                        shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
                } else {
                    shapePath.properties.insert("strokeColor", colorOrBinding(shape, u"stroke"_s, pen.color(), imports));
                }
                if (!pen.dashPattern().isEmpty() && pen.style() != Qt::SolidLine) {
                    QStringList dashValues;
                    for (qreal d : pen.dashPattern())
                        dashValues.append(QString::number(d));
                    shapePath.properties.insert("dashPattern", u"[%1]"_s.arg(dashValues.join(u", "_s)));
                }
                if (pen.capStyle() == Qt::RoundCap)
                    shapePath.properties.insert("capStyle", u"ShapePath.RoundCap"_s);
                else if (pen.capStyle() == Qt::SquareCap)
                    shapePath.properties.insert("capStyle", u"ShapePath.SquareCap"_s);
                if (pen.joinStyle() == Qt::RoundJoin)
                    shapePath.properties.insert("joinStyle", u"ShapePath.RoundJoin"_s);
                else if (pen.joinStyle() == Qt::BevelJoin)
                    shapePath.properties.insert("joinStyle", u"ShapePath.BevelJoin"_s);
                if (shape->brush() != Qt::NoBrush && !hasDiamondTextureFill(shape))
                    shapePath.properties.insert("fillColor", colorOrBinding(shape, u"fill"_s, shape->brush().color(), imports));
                else
                    shapePath.properties.insert("fillColor", u"\"transparent\""_s);
                Element svgPath;
                svgPath.type = "PathSvg";
                svgPath.properties.insert("path", u"\"M %1 0 L %2 0 Q %3 0 %3 %4 L %3 %5 Q %3 %6 %2 %6 L %1 %6 Q 0 %6 0 %5 L 0 %4 Q 0 0 %1 0 Z\""_s
                    .arg(r).arg(w - r).arg(w).arg(r).arg(h - r).arg(h));
                shapePath.children.append(svgPath);
                shapeElem.children.append(shapePath);
                if (filled)
                    *element = shapeElem;
                else
                    element->children.prepend(shapeElem);
            } else {
                if (pen.style() != Qt::NoPen && supportsRectangleBorder()) {
                    qreal dw = quickStrokeWidth(pen, unitScale);
                    outputRect(adjustRectForStroke(path.rect, shape->strokeAlignment(), dw), &rectElement);
                    rectElement.properties.insert("border.width", dw);
                    rectElement.properties.insert("border.color", u"\"%1\""_s.arg(pen.color().name(QColor::HexArgb)));
                }
                if (shape->brush() != Qt::NoBrush && !hasDiamondTextureFill(shape))
                    rectElement.properties.insert("color", colorOrBinding(shape, u"fill"_s, shape->brush().color(), imports));
                else
                    rectElement.properties.insert("color", "\"transparent\"");
            }
        }
        if (!gradientHandled) {
            if (filled)
                *element = rectElement;
            else
                element->children.append(rectElement);
        }
        break; }
    case QPsdAbstractLayerItem::PathInfo::Path: {
        // Non-square ellipses are not emitted as a Rectangle with a radius
        // (that distorts them); they take the Shape path below, which keeps
        // the separate x/y radii.
        // Fall through to Shape for non-circles and complex fills (gradients, textures)
        imports->insert("QtQuick.Shapes");
        element->type = "Shape";
        if (!outputBase(shapeIndex, element, imports))
            return false;
        Element shapePath;
        shapePath.type = "ShapePath";

        // Stroke properties (always output from pen)
        const QPen pen = quickStrokePen(shape);
        if (pen.style() == Qt::NoPen) {
            shapePath.properties.insert("strokeWidth", 0);
            shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
        } else {
            shapePath.properties.insert("strokeWidth", pen.widthF() * unitScale);
            if (pen.brush().gradient()) {
                // Gradient stroke: use first stop color as approximation
                const auto stops = pen.brush().gradient()->stops();
                if (!stops.isEmpty())
                    shapePath.properties.insert("strokeColor", u"\"%1\""_s.arg(stops.first().second.name(QColor::HexArgb)));
                else
                    shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
            } else {
                shapePath.properties.insert("strokeColor", u"\"%1\""_s.arg(pen.color().name(QColor::HexArgb)));
            }
            // Dash pattern
            if (pen.style() != Qt::SolidLine && !pen.dashPattern().isEmpty()) {
                QStringList dashValues;
                for (qreal d : pen.dashPattern())
                    dashValues.append(QString::number(d));
                shapePath.properties.insert("dashPattern", u"[%1]"_s.arg(dashValues.join(u", "_s)));
            }
            // Cap style
            if (pen.capStyle() == Qt::RoundCap)
                shapePath.properties.insert("capStyle", u"ShapePath.RoundCap"_s);
            else if (pen.capStyle() == Qt::SquareCap)
                shapePath.properties.insert("capStyle", u"ShapePath.SquareCap"_s);
            // Join style
            if (pen.joinStyle() == Qt::RoundJoin)
                shapePath.properties.insert("joinStyle", u"ShapePath.RoundJoin"_s);
            else if (pen.joinStyle() == Qt::BevelJoin)
                shapePath.properties.insert("joinStyle", u"ShapePath.BevelJoin"_s);
        }

        // Fill properties
        const QGradient *g = effectiveGradient(shape);
        if (g) {
            switch (g->type()) {
            case QGradient::LinearGradient: {
                const auto linear = reinterpret_cast<const QLinearGradient *>(g);
                const QTransform brushTransform = shape->brush().transform();
                const QPointF gradStart = brushTransform.map(linear->start());
                const QPointF gradEnd = brushTransform.map(linear->finalStop());
                Element gradient;
                gradient.type = "fillGradient: LinearGradient";
                gradient.properties.insert("x1", gradStart.x() * horizontalScale);
                gradient.properties.insert("y1", gradStart.y() * verticalScale);
                gradient.properties.insert("x2", gradEnd.x() * horizontalScale);
                gradient.properties.insert("y2", gradEnd.y() * verticalScale);
                int _stopIdx = 0; for (const auto &stop : linear->stops()) {
                    Element stopElement;
                    stopElement.type = "GradientStop";
                    stopElement.properties.insert("position", stop.first);
                    stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                    gradient.children.append(stopElement);
                }
                shapePath.children.append(gradient);
                break; }
            case QGradient::RadialGradient: {
                const auto radial = reinterpret_cast<const QRadialGradient *>(g);
                Element gradient;
                gradient.type = "fillGradient: RadialGradient";
                gradient.properties.insert("centerX", radial->center().x() * horizontalScale);
                gradient.properties.insert("centerY", radial->center().y() * verticalScale);
                gradient.properties.insert("centerRadius", radial->radius() * std::max(horizontalScale, verticalScale));
                gradient.properties.insert("focalX", radial->focalPoint().x() * horizontalScale);
                gradient.properties.insert("focalY", radial->focalPoint().y() * verticalScale);
                gradient.properties.insert("focalRadius", radial->focalRadius() * std::max(horizontalScale, verticalScale));
                int _stopIdx = 0; for (const auto &stop : radial->stops()) {
                    Element stopElement;
                    stopElement.type = "GradientStop";
                    stopElement.properties.insert("position", stop.first);
                    stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                    gradient.children.append(stopElement);
                }
                shapePath.children.append(gradient);
                break; }
            case QGradient::ConicalGradient: {
                const auto conical = reinterpret_cast<const QConicalGradient *>(g);
                Element gradient;
                gradient.type = "fillGradient: ConicalGradient";
                gradient.properties.insert("centerX", conical->center().x() * horizontalScale);
                gradient.properties.insert("centerY", conical->center().y() * verticalScale);
                gradient.properties.insert("angle", conical->angle());
                int _stopIdx = 0; for (const auto &stop : conical->stops()) {
                    Element stopElement;
                    stopElement.type = "GradientStop";
                    stopElement.properties.insert("position", stop.first);
                    stopElement.properties.insert("color", gradientStopColor(shape, u"fill"_s, _stopIdx++, stop.second, imports));
                    gradient.children.append(stopElement);
                }
                shapePath.children.append(gradient);
                break; }
            default:
                // A gradient kind Qt Quick has no gradient for: left out
                reportUnsupported(shape, u"gradient fill"_s);
                break;
            }
        } else if (hasDiamondTextureFill(shape) || hasPatternPathFill(shape)) {
            // Left out (reportUnsupportedFills())
            shapePath.properties.insert("fillColor", u"\"transparent\""_s);
        } else if (shape->brush() != Qt::NoBrush) {
            shapePath.properties.insert("fillColor", colorOrBinding(shape, u"fill"_s, shape->brush().color(), imports));
        }

        if (!outputPath(path.path, &shapePath))
            return false;
        element->children.append(shapePath);
        break; }
    }
    return true;
}

// The enabled gradient overlays (GrFl) of a layer's effects, in the order
// Photoshop stores them; empty when the effects are switched off.
static QList<QHash<QByteArray, QVariant>> quickGradientOverlays(const QPsdAbstractLayerItem *item)
{
    QList<QHash<QByteArray, QVariant>> ret;
    const auto info = item->record().additionalLayerInformation();
    QByteArray key;
    if (info.contains("lmfx"))
        key = "lmfx";
    else if (info.contains("lfx2"))
        key = "lfx2";
    if (key.isEmpty() || !info.value(key).canConvert<QPsdDescriptor>())
        return ret;
    const auto fx = info.value(key).value<QPsdDescriptor>().data();
    if (!fx.value("masterFXSwitch", true).toBool())
        return ret;
    QVariantList entries;
    if (fx.contains("gradientFillMulti"))
        entries = fx.value("gradientFillMulti").toList();
    else if (fx.contains("GrFl"))
        entries.append(fx.value("GrFl"));
    for (const auto &entry : std::as_const(entries)) {
        if (!entry.canConvert<QPsdDescriptor>())
            continue;
        const auto data = entry.value<QPsdDescriptor>().data();
        if (data.value("enab", false).toBool())
            ret.append(data);
    }
    return ret;
}

// The gradient overlay of a raster layer, drawn natively over the layer's
// own pixels: an Item filling the layer holds a Shape painted with the
// effect's gradient (geometry of QPsdAbstractLayerItem::gradientOverlayImage():
// angle, scale, offset and alignment; colour and opacity stops, reverse
// included, from QPsdAbstractLayerItem::gradient()) at the effect's opacity,
// and is masked by the layer's alpha (a hidden copy of the layer image as
// the mask source). Nothing is painted into the layer image.
// Left out and reported: the blend mode when it is not Normal, every overlay
// after the first, and a diamond overlay (no Qt Quick gradient has its
// shape; outputImage() reports it as "gradient overlay effect").
// MultiEffect turns the mask alpha a into smoothstep(0, 1, a): only
// anti-aliased edges of the layer differ from a linear mask.
void QPsdQmlExporterPlugin::outputRasterGradientOverlay(const QPsdAbstractLayerItem *item, const QString &source,
                                                        Element *element, ImportData *imports) const
{
    if (effectMode() == NoGPU || !item->hasGradientOverlay() || !item->gradient())
        return;
    const auto overlays = quickGradientOverlays(item);
    if (overlays.isEmpty())
        return;
    const auto data = overlays.first();
    const QByteArray type = data.value("Type").value<QPsdEnum>().value();
    if (type == "Dmnd")
        return;
    if (overlays.size() > 1)
        reportUnsupported(item, u"multiple gradient overlays"_s);
    if (item->gradientOverlayBlendMode() != QPsdBlend::Normal)
        reportUnsupported(item, u"gradient overlay blend mode"_s);

    const QSizeF size(item->rect().width() * horizontalScale, item->rect().height() * verticalScale);
    if (size.isEmpty())
        return;

    // The reference box: the layer, or the canvas when not aligned with it
    QRectF box(QPointF(0, 0), size);
    if (!data.value("Algn", true).toBool() && !canvasSize().isEmpty()) {
        box = QRectF(-item->rect().x() * horizontalScale, -item->rect().y() * verticalScale,
                     canvasSize().width() * horizontalScale, canvasSize().height() * verticalScale);
    }
    const auto ofst = data.value("Ofst").value<QPsdDescriptor>().data();
    const QPointF center = box.center()
        + QPointF(ofst.value("Hrzn").value<QPsdUnitFloat>().value() / 100.0 * box.width(),
                  ofst.value("Vrtc").value<QPsdUnitFloat>().value() / 100.0 * box.height());
    const qreal angleDegrees = data.contains("Angl") ? data.value("Angl").value<QPsdUnitFloat>().value() : 90.0;
    const qreal scalePercent = data.value("Scl ").value<QPsdUnitFloat>().value();
    const qreal scale = scalePercent > 0 ? scalePercent / 100.0 : 1.0;
    const qreal angle = qDegreesToRadians(angleDegrees);
    // The gradient direction in y-down coordinates and the extent of the
    // reference box along it
    const QPointF dir(std::cos(angle), -std::sin(angle));
    const qreal length = std::max<qreal>(1e-6, (std::abs(box.width() * dir.x()) + std::abs(box.height() * dir.y())) * scale);

    const QGradient *g = item->gradient();
    Element gradient;
    switch (g->type()) {
    case QGradient::LinearGradient: {
        // Linear, and Reflected with its stops mirrored around the middle
        const QPointF start = center - dir * length / 2;
        const QPointF end = center + dir * length / 2;
        gradient.type = "fillGradient: LinearGradient";
        gradient.properties.insert("x1", start.x());
        gradient.properties.insert("y1", start.y());
        gradient.properties.insert("x2", end.x());
        gradient.properties.insert("y2", end.y());
        break; }
    case QGradient::RadialGradient:
        gradient.type = "fillGradient: RadialGradient";
        gradient.properties.insert("centerX", center.x());
        gradient.properties.insert("centerY", center.y());
        gradient.properties.insert("centerRadius", length / 2);
        gradient.properties.insert("focalX", center.x());
        gradient.properties.insert("focalY", center.y());
        gradient.properties.insert("focalRadius", 0);
        break;
    case QGradient::ConicalGradient:
        // Its stops are already flipped to Qt's counter-clockwise sweep
        gradient.type = "fillGradient: ConicalGradient";
        gradient.properties.insert("centerX", center.x());
        gradient.properties.insert("centerY", center.y());
        gradient.properties.insert("angle", static_cast<const QConicalGradient *>(g)->angle());
        break;
    default:
        return;
    }
    for (const auto &stop : g->stops()) {
        Element stopElement;
        stopElement.type = "GradientStop";
        stopElement.properties.insert("position", stop.first);
        stopElement.properties.insert("color", u"\"%1\""_s.arg(stop.second.name(QColor::HexArgb)));
        gradient.children.append(stopElement);
    }

    imports->insert("QtQuick.Shapes");
    Element shapePath;
    shapePath.type = "ShapePath";
    shapePath.properties.insert("strokeColor", u"\"transparent\""_s);
    shapePath.properties.insert("strokeWidth", 0);
    shapePath.children.append(gradient);
    QPainterPath rectPath;
    rectPath.addRect(QRectF(0, 0, item->rect().width(), item->rect().height()));
    if (!outputPath(rectPath, &shapePath))
        return;
    Element shape;
    shape.type = "Shape";
    shape.properties.insert("anchors.fill", "parent");
    shape.children.append(shapePath);

    // The mask: the layer image again, hidden (an Image is a texture
    // provider of its own; the layer Image itself may be a layer whose
    // texture holds this overlay)
    const QString maskId = u"_gomask_%1"_s.arg(m_maskCounter++);
    Element mask;
    mask.type = "Image";
    mask.id = maskId;
    mask.properties.insert("anchors.fill", "parent");
    mask.properties.insert("source", u"\"images/%1\""_s.arg(source));
    mask.properties.insert("visible", false);

    Element overlay;
    overlay.type = "Item";
    overlay.properties.insert("anchors.fill", "parent");
    if (item->gradientOpacity() < 1.0)
        overlay.properties.insert("opacity", item->gradientOpacity());
    overlay.children.append(mask);
    overlay.children.append(shape);
    Element effect;
    if (effectMode() == Qt5Effects) {
        imports->insert("Qt5Compat.GraphicalEffects as GE");
        effect.type = "GE.OpacityMask";
    } else {
        imports->insert("QtQuick.Effects");
        effect.type = "MultiEffect";
        effect.properties.insert("maskEnabled", true);
        // Soft mask: alpha a maps to smoothstep(0, 1, a), not to a step at 0
        effect.properties.insert("maskThresholdMin", 0.5);
        effect.properties.insert("maskSpreadAtMin", 1.0);
    }
    effect.properties.insert("maskSource", maskId);
    overlay.layers.append(effect);
    element->children.append(overlay);
}

bool QPsdQmlExporterPlugin::outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const
{
    const QPsdImageLayerItem *image = dynamic_cast<const QPsdImageLayerItem *>(model()->layerItem(imageIndex));

    // saveLayerImage() reports none of satin, inner glow and gradient
    // overlay with this value: this function reports each one it does not
    // draw. An export hint's image (isMergedSourceLayer()) has them baked.
    const bool baked = isMergedSourceLayer(image);
    bool overlayDrawn = false;
    const auto reportOverlay = qScopeGuard([&] {
        if (!baked && !overlayDrawn && (image->hasGradientOverlay() || image->gradient()))
            reportUnsupported(image, u"gradient overlay effect"_s);
    });
    QString name = saveLayerImage(image, LayerImageEffects::OmitInnerEffectsAndGradientOverlayDrawnNatively);
    if (!baked && !image->satin().isEmpty() && !drawsSatin(image))
        reportUnsupported(image, u"satin effect"_s);
    if (!baked && !image->innerGlow().isEmpty() && !drawsInnerGlowNatively(image))
        reportUnsupported(image, u"inner glow effect"_s);
    if (name.isEmpty())
        return true;  // Skip image layers with no image data

    // The layer image is exported as it is: effects Qt Quick items do not
    // draw (gradient and pattern strokes, ...) and Dissolve are left out and reported, not painted into the image
    reportUnsupportedEffects(image);

    element->type = "Image";
    if (!outputBase(imageIndex, element, imports))
        return false;
    element->properties.insert("source", u"\"images/%1\""_s.arg(name));
    // The scale mode of a Figma image fill (Unspecified for a PSD-made
    // layer, which keeps PreserveAspectFit): FILL covers the box and is
    // clipped to it, FIT contains, STRETCH is the Image default, TILE
    // repeats the picture at its own size.
    switch (image->imageFit()) {
    case QPsdImageLayerItem::Fill:
        element->properties.insert("fillMode", "Image.PreserveAspectCrop");
        element->properties.insert("clip", true);
        break;
    case QPsdImageLayerItem::Stretch:
        element->properties.insert("fillMode", "Image.Stretch");
        // Image has no fill transform (crop, offset, rotation of the picture)
        if (image->hasImageTransform() && !image->imageTransform().isIdentity())
            reportUnsupported(image, u"image fill transform"_s);
        break;
    case QPsdImageLayerItem::Tile:
        element->properties.insert("fillMode", "Image.Tile");
        // Image.Tile repeats at the picture's own size; no tile scale
        if (image->tileScale() > 0 && !qFuzzyCompare(image->tileScale(), 1.0))
            reportUnsupported(image, u"image fill tile scale"_s);
        break;
    case QPsdImageLayerItem::Fit:
    case QPsdImageLayerItem::Unspecified:
        element->properties.insert("fillMode", "Image.PreserveAspectFit");
        break;
    }

    const auto childCount = element->children.size();
    outputRasterGradientOverlay(image, name, element, imports);
    overlayDrawn = element->children.size() > childCount; // it adds the overlay Item
    outputGradientStrokeEffects(image, element, imports);

    // A solid stroke is a native Rectangle border
    const auto *border = image->border();
    if (border && border->isEnable() && border->fillType() == QPsdBorder::Solid
        && supportsRectangleBorder()) {
        Element wrapper;
        wrapper.type = "Rectangle";
        const qreal bw = border->size() * unitScale;
        // Qt Quick draws borders inside the rect; adjust for PSD stroke position
        qreal expand = 0;
        if (border->position() == QPsdBorder::Outer)
            expand = bw;
        else if (border->position() == QPsdBorder::Center)
            expand = bw / 2.0;
        if (expand > 0) {
            QRect baseRect = computeBaseRect(imageIndex);
            QRectF expanded(baseRect.x() - expand, baseRect.y() - expand,
                            baseRect.width() + expand * 2, baseRect.height() + expand * 2);
            if (!outputBase(imageIndex, &wrapper, imports, expanded.toRect()))
                return false;
            // Position image inside wrapper at the expand offset
            element->properties.remove("x");
            element->properties.remove("y");
            element->properties.insert("x", expand);
            element->properties.insert("y", expand);
        } else {
            if (!outputBase(imageIndex, &wrapper, imports))
                return false;
            element->properties.remove("x");
            element->properties.remove("y");
            element->properties.insert("anchors.fill", "parent");
        }
        // The wrapper carries the layer's opacity and effects; keeping them on
        // the image as well would apply a drop shadow or opacity twice. The
        // color overlay colors the layer pixels only, not the stroke.
        const auto isColorOverlay = [](const Element &layer) {
            return isColorOverlayEffect(layer) || isBevelEffect(layer)
                || isInnerGlowEffect(layer)
                || isInnerShadowEffect(layer)
                || layer.id.startsWith("_satin_"_L1); // satin, as the overlay, is on the pixels
        };
        element->properties.remove("opacity");
        element->layers.removeIf([&](const Element &layer) { return !isColorOverlay(layer); });
        wrapper.layers.removeIf(isColorOverlay);
        // (the inner glow or shadow stays on the image, which sets its own layer.enabled)
        if (wrapper.layers.isEmpty()
            && wrapper.properties.value("layer.enabled"_L1).toString() == innerGlowLayerEnabled)
            wrapper.properties.remove("layer.enabled"_L1);
        wrapper.properties.insert("color", "\"transparent\"");
        wrapper.children.append(*element);
        if (expand > 0) {
            wrapper.properties.insert("border.width", bw);
            wrapper.properties.insert("border.color", u"\"%1\""_s.arg(border->color().name(QColor::HexArgb)));
        } else {
            // An inside stroke covers the layer: the wrapper's own border
            // would be drawn under the image, so draw it on top
            Element overlay;
            overlay.type = "Rectangle";
            overlay.properties.insert("anchors.fill", "parent");
            overlay.properties.insert("color", "\"transparent\"");
            overlay.properties.insert("border.width", bw);
            overlay.properties.insert("border.color", u"\"%1\""_s.arg(border->color().name(QColor::HexArgb)));
            wrapper.children.append(overlay);
        }
        *element = wrapper;
    }

    return true;
}

// Whether the picture outputImage() wrote for an image layer has the layer's
// raster mask in its alpha, at the right place. saveLayerImage() multiplies
// the mask in pixel by pixel at the layer rect's size, so a file without an
// alpha channel (a linked JPEG) lost it, and in a picture of another size (a
// scaled linked file, imageScaling) it is misplaced; those need the mask at
// runtime. An element without a picture has nothing to mask.
static bool savedImageHasLayerMask(const QPsdAbstractLayerItem *item,
                                   const QPsdQmlExporterPlugin::Element &element, const QDir &dir)
{
    using Element = QPsdQmlExporterPlugin::Element;
    // A solid stroke wraps the Image in a Rectangle
    const Element *image = &element;
    if (image->type != "Image"_L1) {
        const auto it = std::find_if(element.children.cbegin(), element.children.cend(),
                                     [](const Element &child) { return child.type == "Image"_L1; });
        if (it == element.children.cend())
            return true;
        image = &*it;
    }
    // "images/name.png", quoted as in the QML
    const QString source = image->properties.value(u"source"_s).toString();
    QImageReader reader(dir.absoluteFilePath(source.mid(1, source.size() - 2)));
    if (reader.size() != item->rect().size())
        return false;
    // The format comes from the header; not every handler tells it
    const QImage::Format format = reader.imageFormat();
    return format != QImage::Format_Invalid ? QImage::toPixelFormat(format).alphaUsage() == QPixelFormat::UsesAlpha
                                            : reader.read().hasAlphaChannel();
}

// Whether the raster mask hides any of the layer: not when every mask pixel
// shows the layer, and so does the default colour or no part of the layer
// rect lies outside the mask rect
static bool layerMaskHidesPixels(const QPsdAbstractLayerItem *item)
{
    if (item->layerMaskDensity() == 0)
        return false;
    const QRect maskRect(item->layerMaskRect().topLeft(), item->layerMask().size());
    if (item->layerMaskDefaultColor() < 255
        && (item->rect().isEmpty() || !maskRect.contains(item->rect())))
        return true;
    const QImage mask = item->layerMask().convertToFormat(QImage::Format_Grayscale8);
    for (int y = 0; y < mask.height(); ++y) {
        const uchar *line = mask.constScanLine(y);
        if (std::any_of(line, line + mask.width(), [](uchar value) { return value < 255; }))
            return true;
    }
    return false;
}

// The Dissolve blend mode of a leaf layer, drawn by applyDissolve() outside
// NoGPU (Qt for MCUs runs in NoGPU) on an element that is drawn itself (an
// element without a type of its own carries no layer effect).
bool QPsdQmlExporterPlugin::drawsDissolve(const QPsdAbstractLayerItem *item, const Element &element) const
{
    return item && effectMode() != NoGPU && item->type() != QPsdAbstractLayerItem::Folder
        && item->record().blendMode() == QPsdBlend::Dissolve && !element.type.trimmed().isEmpty();
}

// Dissolve as the last layer.effect of the layer's element: a ShaderEffect
// running dissolve.frag.qsb shows each pixel fully opaque when a
// deterministic per-pixel threshold lies below its alpha times the layer
// opacity, and not at all otherwise, as Photoshop does (its own noise
// pattern cannot be reproduced; the share of opaque pixels is the same).
// The layer opacity moves from the element into the shader. Nothing is
// baked: the layer image keeps its own pixels. The software scene graph
// runs no ShaderEffect: there, when the dissolve is the element's only
// layer effect, the layer shows as a Normal layer with its own opacity.
void QPsdQmlExporterPlugin::applyDissolve(const QPsdAbstractLayerItem *item, Element *element) const
{
    if (!drawsDissolve(item, *element))
        return;
    const QVariant elementOpacity = element->properties.value(u"opacity"_s);
    const bool numeric = elementOpacity.typeId() == QMetaType::Double
        || elementOpacity.typeId() == QMetaType::Float || elementOpacity.typeId() == QMetaType::Int;
    const qreal opacity = numeric ? std::clamp(elementOpacity.toDouble(), 0.0, 1.0) : 1.0;

    Element effect;
    effect.type = "ShaderEffect";
    effect.properties.insert("fragmentShader", u"\"dissolve.frag.qsb\""_s);
    effect.properties.insert("property real dissolveOpacity", opacity);
    // The hash runs on texels of the layer texture, one per item pixel
    effect.properties.insert("property real texW", u"width"_s);
    effect.properties.insert("property real texH", u"height"_s);

    const bool onlyEffect = element->layers.isEmpty() && !element->properties.contains(u"layer.enabled"_s);
    element->layers.append(effect);
    if (numeric)
        element->properties.remove(u"opacity"_s);
    if (onlyEffect) {
        element->properties.insert("layer.enabled", innerGlowLayerEnabled);
        if (numeric && opacity < 1.0)
            element->properties.insert("opacity",
                u"GraphicsInfo.api === GraphicsInfo.Software ? %1 : 1"_s.arg(opacity));
    }
    m_needsDissolveShader = true;
}

bool QPsdQmlExporterPlugin::traverseTree(const QModelIndex &index, Element *parent, ImportData *imports, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload, QPsdBlend::Mode groupBlendMode) const
{
    const QPsdAbstractLayerItem *item = model()->layerItem(index);
    const auto hint = model()->layerHint(index);;
    // The master content drawn inline in an instance repeats the master's
    // layers: their ids would clash with the master's own elements
    const auto id = m_inlinedInstanceDepth > 0 ? QString() : toLowerCamelCase(hint.id);
    auto type = hint.type;
    if (hintOverload.has_value()) {
        type = *hintOverload;
    }

    // Layer is consumed by a Native Button's textSource/imageSource; the
    // button emits its content, so don't emit this layer standalone.
    if (isMergedSource(index))
        return true;

    // Instance reference: the layer points at a component master that has
    // already been (or will be) emitted as its own .ui.qml. Emit a bare
    // reference at the instance's geometry and skip the resolved snapshot.
    // When the master is not written as a component file (no Component
    // hint), the type does not exist: the instance is exported as a folder
    // below and outputFolder() draws the master's content inline.
    if (item && !item->referencedComponent().isEmpty()
        && componentFileWritten(model(), item->referencedComponent())) {
        Element element;
        element.type = item->referencedComponent();
        element.id = id;
        if (!id.isEmpty())
            exports->insert(id);
        if (!outputBase(index, &element, imports))
            return false;
        if (!hint.visible || !item->isVisible())
            element.properties.insert("visible", false);
        parent->children.append(element);
        return true;
    }

    // The blend mode, clip and raster mask of a layer with a Native or
    // Component hint: only the Embed branch below draws them
    const auto reportCompositing = [&](bool blendReported, bool maskInImage) {
        const auto mode = QPsdUnsupportedNames::effectiveBlendMode(item);
        if (!blendReported && mode != QPsdBlend::Normal && mode != QPsdBlend::PassThrough
            && mode != QPsdBlend::Invalid) {
            reportUnsupported(item, (item->type() == QPsdAbstractLayerItem::Folder
                                         ? u"group blend mode %1"_s : u"blend mode %1"_s)
                                        .arg(blendModeName(mode)));
        }
        if (model()->guiLayerTreeItemModel()->clippingMaskIndex(model()->mapToSource(index)).isValid())
            reportUnsupported(item, u"clipping mask"_s);
        if (!maskInImage && !item->layerMask().isNull() && layerMaskHidesPixels(item))
            reportUnsupported(item, u"layer mask"_s);
    };

    switch (type) {
    case QPsdExporterTreeItemModel::ExportHint::Embed: {
        Element element;
        element.id = id;
        if (!hint.visible || (item && !item->isVisible() && !hint.properties.contains("visible"_L1)))
            element.properties.insert("visible", false);
        if (!id.isEmpty())
            exports->insert(id);
        // Clipping mask: NonBase layers are clipped to their base layer's alpha
        const auto *guiModel = static_cast<const QPsdExporterTreeItemModel *>(model())->guiLayerTreeItemModel();
        const QModelIndex sourceIndex = static_cast<const QPsdExporterTreeItemModel *>(model())->mapToSource(index);
        const QModelIndex clipBaseSourceIndex = guiModel->clippingMaskIndex(sourceIndex);

        // Adjustment layers modify all layers below them via ShaderEffect.
        // Handle them before the clipping-mask branch: a clipped adjustment
        // applies only within its base layer's coverage (previously it was
        // silently dropped there). Disabled adjustments must not render.
        if (item && item->type() == QPsdAbstractLayerItem::Adjustment) {
            if (hint.visible && item->isVisible()) {
                const QPsdAbstractLayerItem *clipBase = clipBaseSourceIndex.isValid()
                    ? guiModel->layerItem(clipBaseSourceIndex) : nullptr;
                // The adjustment moves the layers below into an Item of
                // their own: glows are blended before that
                resolveOuterGlows(index.parent(), parent, imports);
                applyAdjustmentLayer(item, parent, imports, clipBase);
            }
            break;
        }

        // Clipping group: a clipped layer is exported as it would be without
        // the clip and masked natively by its base layer's alpha below (Qt
        // Quick); where the target has no mask (NoGPU, Qt for MCUs) or the
        // base produced no element, the clip is left out and reported. A
        // base layer gets an id so its clipped layers can refer to it.
        const bool isClipped = clipBaseSourceIndex.isValid();
        bool isClipBase = false;
        if (effectMode() != NoGPU && item && item->type() != QPsdAbstractLayerItem::Adjustment) {
            const QModelIndex sourceParent = sourceIndex.parent();
            for (int row = sourceIndex.row() - 1; row >= 0 && !isClipBase; --row) {
                const QModelIndex sibling = guiModel->index(row, 0, sourceParent);
                const auto *siblingItem = guiModel->layerItem(sibling);
                isClipBase = siblingItem && siblingItem->type() != QPsdAbstractLayerItem::Adjustment
                    && guiModel->clippingMaskIndex(sibling) == sourceIndex;
            }
        }

        bool generated = false;
        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            generated = outputFolder(index, &element, imports, exports, groupBlendMode);
            // A pass-through group whose Item adds nothing: its layers go to
            // the parent, which blends them against the real background.
            // The same condition made outputFolder() leave them unblended.
            // (a clipping base or a clipped group keeps its own Item)
            if (generated && effectMode() != NoGPU && !isClipBase && !isClipped
                && model()->layerHint(index).type == QPsdExporterTreeItemModel::ExportHint::Embed
                && inlinesIntoParent(item, element)) {
                // Without an Item of its own there is nothing to glow
                reportOuterGlow(item);
                parent->children.append(element.children);
                return true;
            }
            break; }
        case QPsdAbstractLayerItem::Text: {
            generated = outputText(index, &element, imports);
            break; }
        case QPsdAbstractLayerItem::Shape: {
            generated = outputShape(index, &element, imports);
            break; }
        case QPsdAbstractLayerItem::Image: {
            generated = outputImage(index, &element, imports);
            break; }
        default:
            return true;
        }
        if (!generated)
            return false;

        // An image layer whose saved picture already has the raster mask in
        // its alpha gets no mask or clip on top: it would add nothing, cut
        // off the layer's drop shadow, and keep the layer from being drawn
        // where MultiEffect does not run (software scene graph, NoGPU).
        const bool maskInImage = !item->layerMask().isNull() && item->type() == QPsdAbstractLayerItem::Image
            && savedImageHasLayerMask(item, element, dir);

        // A hard rectangular layer mask (every mask pixel opaque, nothing
        // shown outside its rect, full density) is a rectangular clip: the
        // layer goes into a clip: true Item at the mask rect, which every
        // scene graph backend draws (the software one and NoGPU run no
        // shader). Only for a plain leaf layer: no layer effect,
        // blend, clipping group, id or anchors that the wrapper would
        // change; the others take the shader mask below.
        bool clippedToMaskRect = false;
        if (!item->layerMask().isNull() && !maskInImage
            && item->type() != QPsdAbstractLayerItem::Folder
            && item->layerMaskDensity() == 255 && item->layerMaskDefaultColor() == 0
            && !item->rect().isEmpty() && element.layers.isEmpty()
            && !isClipBase && !isClipped && id.isEmpty()
            && !element.properties.contains(u"property string blendMode"_s)
            && !drawsDissolve(item, element)) {
            const auto isNumber = [](const QVariant &v) {
                return v.typeId() == QMetaType::Double || v.typeId() == QMetaType::Int;
            };
            const auto blends = [this](QPsdBlend::Mode mode) {
                return effectMode() != NoGPU && mode != QPsdBlend::Normal && mode != QPsdBlend::PassThrough
                    && mode != QPsdBlend::Invalid && mode != QPsdBlend::Dissolve;
            };
            const QImage hardMask = item->layerMask().convertToFormat(QImage::Format_Grayscale8);
            bool opaque = isNumber(element.properties.value(u"x"_s)) && isNumber(element.properties.value(u"y"_s))
                && !blends(item->record().blendMode()) && !blends(groupBlendMode);
            for (int y = 0; opaque && y < hardMask.height(); ++y) {
                const uchar *line = hardMask.constScanLine(y);
                for (int x = 0; opaque && x < hardMask.width(); ++x)
                    opaque = line[x] == 255;
            }
            if (opaque) {
                const QRect frame = item->rect();
                const qint64 maskLeft = qint64(item->layerMaskRect().left()) - frame.left();
                const qint64 maskTop = qint64(item->layerMaskRect().top()) - frame.top();
                Element wrapper;
                wrapper.type = "Item";
                wrapper.properties.insert("clip", true);
                wrapper.properties.insert("x", element.properties.value(u"x"_s).toDouble() + maskLeft * horizontalScale);
                wrapper.properties.insert("y", element.properties.value(u"y"_s).toDouble() + maskTop * verticalScale);
                wrapper.properties.insert("width", hardMask.width() * horizontalScale);
                wrapper.properties.insert("height", hardMask.height() * verticalScale);
                element.properties.insert("x", -maskLeft * horizontalScale);
                element.properties.insert("y", -maskTop * verticalScale);
                wrapper.children.append(element);
                element = wrapper;
                clippedToMaskRect = true;
            }
        }

        const bool touchWrapped = !id.isEmpty()
            && (hint.interactive || hint.baseElement == QPsdExporterTreeItemModel::ExportHint::NativeComponent::TouchArea);

        // Record the id the clipped layers above refer to
        const auto registerClipBase = [&](Element *base) {
            // (a base inside inlined master content re-registers the
            // master's index, which does not grow the hash: it takes a
            // name of its own so that it repeats no other base's id)
            if (!touchWrapped && base->id.isEmpty()) {
                if (!id.isEmpty())
                    base->id = id;
                else if (m_inlinedInstanceDepth > 0)
                    base->id = u"_clipbase_i%1"_s.arg(m_maskCounter++);
                else
                    base->id = u"_clipbase_%1"_s.arg(m_clipBaseIds.size());
            }
            m_clipBaseIds.insert(QPersistentModelIndex(sourceIndex), touchWrapped ? id : base->id);
        };
        bool clipBaseRegistered = false;
        bool textInMaskItem = false; // element is the Item around a masked text

        // The raster layer mask multiplies the layer in a ShaderEffect
        // running layermask.frag.qsb (all layer types, but not an image
        // layer that has it in its picture). NoGPU (and Qt for MCUs) runs no
        // shader: the layer is drawn unmasked, and a mask that hides any of
        // it is reported.
        const bool runtimeMask = !item->layerMask().isNull() && !maskInImage && !clippedToMaskRect;
        if (runtimeMask && effectMode() == NoGPU) {
            if (layerMaskHidesPixels(item))
                reportUnsupported(item, u"layer mask"_s);
        } else if (runtimeMask) {
            const QString maskId = u"_rmask_%1"_s.arg(m_maskCounter++);
            // The shader stretches its mask source over the masked item and
            // takes the source's alpha channel. The item covers the
            // layer rect; an item with an empty rect fills its parent.
            QRect frame = item->rect();
            for (QModelIndex up = index.parent(); frame.isEmpty(); up = up.parent()) {
                const auto *upItem = up.isValid() ? model()->layerItem(up) : nullptr;
                if (!upItem) {
                    frame = QRect(QPoint(0, 0), canvasSize());
                    break;
                }
                frame = upItem->rect();
            }
            // A Text has the box of its font, turned with the text, not the
            // layer rect: the mask goes on an Item around it that covers the
            // canvas from the parent's origin on. (Not for a text placed by
            // anchors or a touch area, whose position is not known here.)
            if (item->type() == QPsdAbstractLayerItem::Text && !touchWrapped
                && element.properties.contains(u"x"_s) && element.properties.contains(u"y"_s)) {
                const QPoint inParent = computeBaseRect(index).topLeft() + artboardChildOffset(index);
                frame = QRect(item->rect().topLeft() - inParent, canvasSize());
                Element wrapper;
                wrapper.type = "Item";
                wrapper.properties.insert("x", 0);
                wrapper.properties.insert("y", 0);
                wrapper.properties.insert("width", frame.width() * horizontalScale);
                wrapper.properties.insert("height", frame.height() * verticalScale);
                // The text element keeps its id: the exported property alias
                // and the layers clipped to it refer to the text, not to
                // this Item. The Item sits at the parent's origin, so the
                // text's position is still the one in the parent.
                if (isClipBase) {
                    registerClipBase(&element);
                    clipBaseRegistered = true;
                }
                wrapper.children.append(element);
                element = wrapper;
                textInMaskItem = true;
            }
            // Photoshop's mask has its own rect; outside it the default
            // color applies. Density scales how much the mask hides. The
            // source is an Item over the frame: the mask pixels as alpha at
            // their rect and Rectangles in the default coverage around them,
            // so no image larger than the decoded mask is ever allocated.
            const int density = item->layerMaskDensity();
            const auto coverage = [density](int value) {
                return 255 - density * (255 - value) / 255;
            };
            const QImage layerMask = item->layerMask().convertToFormat(QImage::Format_Grayscale8);
            QImage maskAlpha;
            if (!layerMask.isNull())
                maskAlpha = QImage(layerMask.size(), QImage::Format_ARGB32);
            for (int y = 0; y < maskAlpha.height(); ++y) {
                const uchar *src = layerMask.constScanLine(y);
                auto *dst = reinterpret_cast<QRgb *>(maskAlpha.scanLine(y));
                for (int x = 0; x < maskAlpha.width(); ++x)
                    dst[x] = qRgba(0, 0, 0, coverage(src[x]));
            }
            const QString maskName = maskAlpha.isNull() ? QString() : imageStore.save(
                imageFileName(item->name() + "_mask"_L1, "PNG"_L1), maskAlpha, "PNG");
            if (!maskName.isEmpty()) {
                // Frame-relative geometry in 64 bits: the rects come from the
                // file and their differences may not fit in an int
                const qint64 frameWidth = qint64(frame.right()) - frame.left() + 1;
                const qint64 frameHeight = qint64(frame.bottom()) - frame.top() + 1;
                const QRect maskRect = item->layerMaskRect();
                const qint64 maskLeft = qint64(maskRect.left()) - frame.left();
                const qint64 maskTop = qint64(maskRect.top()) - frame.top();
                const qint64 maskRight = maskLeft + maskAlpha.width();
                const qint64 maskBottom = maskTop + maskAlpha.height();

                Element maskItem;
                maskItem.type = "Item";
                maskItem.id = maskId;
                maskItem.properties.insert("visible", false);
                maskItem.properties.insert("layer.enabled", true);
                maskItem.properties.insert("width", frameWidth * horizontalScale);
                maskItem.properties.insert("height", frameHeight * verticalScale);

                const auto box = [&](Element *e, qint64 x, qint64 y, qint64 w, qint64 h) {
                    e->properties.insert("x", x * horizontalScale);
                    e->properties.insert("y", y * verticalScale);
                    e->properties.insert("width", w * horizontalScale);
                    e->properties.insert("height", h * verticalScale);
                };
                // The default coverage on the frame outside the mask rect
                const int outside = coverage(item->layerMaskDefaultColor());
                if (outside > 0) {
                    const qint64 left = std::clamp<qint64>(maskLeft, 0, frameWidth);
                    const qint64 right = std::clamp<qint64>(maskRight, 0, frameWidth);
                    const qint64 top = std::clamp<qint64>(maskTop, 0, frameHeight);
                    const qint64 bottom = std::clamp<qint64>(maskBottom, 0, frameHeight);
                    const QString color = u"\"%1\""_s.arg(QColor(0, 0, 0, outside).name(QColor::HexArgb));
                    const qint64 bands[4][4] = {
                        { 0, 0, frameWidth, top },
                        { 0, bottom, frameWidth, frameHeight - bottom },
                        { 0, top, left, bottom - top },
                        { right, top, frameWidth - right, bottom - top },
                    };
                    for (const auto &band : bands) {
                        if (band[2] <= 0 || band[3] <= 0)
                            continue;
                        Element rect;
                        rect.type = "Rectangle";
                        box(&rect, band[0], band[1], band[2], band[3]);
                        rect.properties.insert("color", color);
                        maskItem.children.append(rect);
                    }
                }
                Element pixels;
                pixels.type = "Image";
                box(&pixels, maskLeft, maskTop, maskAlpha.width(), maskAlpha.height());
                pixels.properties.insert("source", u"\"images/%1\""_s.arg(maskName));
                maskItem.children.append(pixels);
                element.children.prepend(maskItem);

                Element effect;
                effect.type = "ShaderEffect";
                effect.properties.insert("fragmentShader", u"\"layermask.frag.qsb\""_s);
                effect.properties.insert("property var maskSource", maskId);
                // The software scene graph runs no ShaderEffect: it shows the
                // layer without its mask, as for the other shader effects
                if (element.layers.isEmpty() && !element.properties.contains(u"layer.enabled"_s))
                    element.properties.insert("layer.enabled", innerGlowLayerEnabled);
                element.layers.append(effect);
                m_needsLayerMaskShader = true;
            }
        }

        // Clipping mask: the base layer's element, read through a
        // ShaderEffectSource over this element's area, is the mask of the
        // layer. Both elements are children of the same item, so the area
        // is this element's offset from the base.
        if (isClipped) {
            const QString baseId = m_clipBaseIds.value(QPersistentModelIndex(clipBaseSourceIndex));
            // An element without a type of its own (nothing drawn, or
            // children emitted into the parent) carries no layer effect
            if (effectMode() == NoGPU || baseId.isEmpty() || element.type.trimmed().isEmpty()) {
                reportUnsupported(item, u"clipping mask"_s);
            } else {
                const QString clipId = u"_clip_%1"_s.arg(m_maskCounter++);
                // A touch area takes the layer's position; the element sits at its origin
                const QString self = touchWrapped ? u"parent.parent"_s : u"parent"_s;
                Element source;
                source.type = "ShaderEffectSource";
                source.id = clipId;
                source.properties.insert("visible", false);
                source.properties.insert("anchors.fill", "parent");
                source.properties.insert("sourceItem", baseId);
                source.properties.insert("sourceRect",
                    u"Qt.rect(%1.x - %2.x, %1.y - %2.y, width, height)"_s.arg(self, baseId));
                element.children.prepend(source);

                Element effect;
                if (effectMode() == Qt5Effects) {
                    imports->insert("Qt5Compat.GraphicalEffects as GE");
                    effect.type = "GE.OpacityMask";
                } else {
                    imports->insert("QtQuick.Effects");
                    effect.type = "MultiEffect";
                    effect.properties.insert("maskEnabled", true);
                }
                effect.properties.insert("maskSource", clipId);
                element.layers.append(effect);
            }
        }

        // Determine effective blend mode for leaf items
        if (item->type() != QPsdAbstractLayerItem::Folder) {
            QPsdBlend::Mode effectiveMode = QPsdBlend::Invalid;
            // Leaf's own blend mode takes priority
            auto leafMode = item->record().blendMode();
            if (leafMode == QPsdBlend::Dissolve) {
                // Drawn by a ShaderEffect where the scene graph runs one;
                // otherwise left out: the layer composites like a Normal
                // one, with its own opacity
                if (drawsDissolve(item, element))
                    applyDissolve(item, &element);
                else
                    reportUnsupported(item, u"blend mode Dissolve"_s);
                leafMode = QPsdBlend::Normal;
            }
            if (leafMode != QPsdBlend::Normal && leafMode != QPsdBlend::PassThrough && leafMode != QPsdBlend::Invalid) {
                effectiveMode = leafMode;
            } else if (groupBlendMode != QPsdBlend::PassThrough && groupBlendMode != QPsdBlend::Invalid) {
                effectiveMode = groupBlendMode;
            }
            if (effectiveMode != QPsdBlend::Invalid && effectMode() == NoGPU) {
                // No blend shader: the layer is drawn Normal. A blend
                // inherited from a group was reported on the group.
                if (effectiveMode == leafMode)
                    reportUnsupported(item, u"blend mode %1"_s.arg(blendModeName(leafMode)));
            } else if (effectiveMode != QPsdBlend::Invalid) {
                // applyBlendModes() puts the element in a layer. One of its
                // own is only for an opacity, which applies to the composite
                // of its parts; see compositedInParent()
                if (element.properties.contains("opacity"_L1))
                    enableLayer(&element);
                const auto modeStr = blendModeString(effectiveMode);
                if (!modeStr.isEmpty())
                    element.properties.insert("property string blendMode", u"\"%1\""_s.arg(modeStr));
            }
        }

        const bool hasRenderableContent = !element.type.isEmpty()
                                          || !element.children.isEmpty()
                                          || !element.layers.isEmpty();
        if (!hasRenderableContent)
            return true;

        // A glow follows the coverage of the finished element. That of a
        // clipped layer would have to be clipped as well, and that of a
        // Dissolve layer would follow the dither.
        const bool glowDrawable = !isClipped && !drawsDissolve(item, element);

        if (isClipBase && !clipBaseRegistered)
            registerClipBase(&element);

        if (!id.isEmpty()) {
            if (hint.interactive || hint.baseElement == QPsdExporterTreeItemModel::ExportHint::NativeComponent::TouchArea) {
                Element touchArea { "MouseArea", id };
                outputBase(index, &touchArea, imports);
                touchArea.layers.clear();
                if (!hint.visible || (item && !item->isVisible() && !hint.properties.contains("visible"_L1)))
                    touchArea.properties.insert("visible", "false");
                element.id = QString();
                element.properties.remove("x");
                element.properties.remove("y");
                element.properties.remove("visible");
                touchArea.children.append(element);
                appendWithOuterGlow(item, touchArea, glowDrawable, textInMaskItem, parent);
            } else {
                appendWithOuterGlow(item, element, glowDrawable, textInMaskItem, parent);
            }
            exports->insert(id);
        } else {
            appendWithOuterGlow(item, element, glowDrawable, textInMaskItem, parent);
        }
        break; }
    case QPsdExporterTreeItemModel::ExportHint::Native: {
        Element element;
        switch (hint.baseElement) {
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
            element.type = "Rectangle";
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::TouchArea:
            element.type = "MouseArea";
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted:
            imports->insert("QtQuick.Controls");
            element.type = "Button";
            if (buttonHighlightedSupported())
                element.properties.insert("highlighted", (hint.baseElement == QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted));
            if (indexMergeMap.contains(index)) {
                const auto &mergedLayers = indexMergeMap.values(index);
                for (const auto &mergedIndex : mergedLayers) {
                    const QPsdAbstractLayerItem *i = model()->layerItem(mergedIndex);
                    switch (i->type()) {
                    case QPsdAbstractLayerItem::Text: {
                        const auto *textItem = reinterpret_cast<const QPsdTextLayerItem *>(i);
                        const auto runs = textItem->runs();
                        bool first = true;
                        QString text;
                        for (const auto &run : runs) {
                            if (first) {
                                if (supportsFontFamily())
                                    element.properties.insert("font.family", u"\"%1\""_s.arg(run.font.family()));
                                element.properties.insert("font.pixelSize", std::round(run.font.pointSizeF() * fontScaleFactor));
                                first = false;
                            }
                            text += run.text;
                        }
                        // The Button takes the first run's font size (and
                        // family) only: the other runs' styles are left out
                        for (const auto &run : runs) {
                            if (run.font != runs.first().font || run.color != runs.first().color) {
                                reportUnsupported(i, u"mixed run styles"_s);
                                break;
                            }
                        }
                        text = text.trimmed();
                        text.replace("\n"_L1, "\\n"_L1);
                        // Translatable lives on the Native Button itself
                        // (the layer that owns the textSource hint).
                        const bool translatable = hint.properties.contains("translatable"_L1);
                        element.properties.insert("text",
                            translatable
                                ? u"qsTr(\"%1\" /* from textSource */)"_s.arg(text)
                                : u"\"%1\""_s.arg(text));
                        break; }
                    case QPsdAbstractLayerItem::Image:
                    case QPsdAbstractLayerItem::Shape: {
                        const QString name = saveLayerImage(i);
                        element.properties.insert("icon.source", u"\"images/%1\""_s.arg(name));
                        break; }
                    default:
                        // A group or an adjustment layer: the button consumes
                        // it and has no property for it
                        reportUnsupported(i, u"native button content layer"_s);
                    }
                }
            }
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::CheckBox:
            imports->insert("QtQuick.Controls");
            element.type = "CheckBox";
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::ComboBox:
            imports->insert("QtQuick.Controls");
            element.type = "ComboBox";
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::RadioButton:
            imports->insert("QtQuick.Controls");
            element.type = "RadioButton";
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Slider:
            imports->insert("QtQuick.Controls");
            element.type = "Slider";
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::SpinBox:
            imports->insert("QtQuick.Controls");
            element.type = "SpinBox";
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Switch:
            imports->insert("QtQuick.Controls");
            element.type = "Switch";
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::TabBar:
            imports->insert("QtQuick.Controls");
            element.type = "TabBar";
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::TabButton:
            imports->insert("QtQuick.Controls");
            element.type = "TabButton";
            break;
        }
        element.id = id;
        if (!hint.visible || (item && !item->isVisible() && !hint.properties.contains("visible"_L1)))
            element.properties.insert("visible", false);
        if (!id.isEmpty())
            exports->insert(id);
        if (!outputBase(index, &element, imports))
            return false;
        reportUnsupportedEffects(item, false);
        reportCompositing(false, false);
        parent->children.append(element);
        break; }
    case QPsdExporterTreeItemModel::ExportHint::Component: {
        ImportData i;
        i.insert("QtQuick");
        ExportData x;

        Element component;
        bool generated = false;

        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            generated = outputFolder(index, &component, &i, &x, groupBlendMode);
            break; }
        case QPsdAbstractLayerItem::Text: {
            generated = outputText(index, &component, &i);
            break; }
        case QPsdAbstractLayerItem::Shape: {
            generated = outputShape(index, &component, &i);
            break; }
        case QPsdAbstractLayerItem::Image: {
            generated = outputImage(index, &component, &i);
            break; }
        case QPsdAbstractLayerItem::Adjustment:
            // TODO: adjustment layers in Component mode. Until then the
            // adjustment is left out and reported.
            if (hint.visible && item->isVisible()) {
                const auto *adjustment = dynamic_cast<const QPsdAdjustmentLayerItem *>(item);
                if (isIdentityAdjustment(adjustment))
                    return true;
                reportUnsupported(item, u"adjustment layer %1"_s.arg(
                    adjustmentKindName(adjustment ? adjustment->adjustmentKey() : QByteArray())).trimmed());
            }
            return true;
        default:
            return true;
        }
        if (!generated)
            return false;
        // The glow lies behind the layer, outside the component's own root
        reportOuterGlow(item);
        // outputFolder() reports a group's blend mode in NoGPU, and the
        // picture of an image layer may have the mask in its alpha
        reportCompositing(effectMode() == NoGPU && item->type() == QPsdAbstractLayerItem::Folder,
                          item->type() == QPsdAbstractLayerItem::Image
                              && savedImageHasLayerMask(item, component, dir));
        switch (hint.baseElement) {
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
            component.type = "Item";
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::TouchArea:
            component.type = "MouseArea";
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted:
            i.insert("QtQuick.Controls");
            component.type = "Button";
            if (buttonHighlightedSupported())
                component.properties.insert("highlighted", (hint.baseElement == QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted));
            break;
        }
        // Component files have their own coordinate space; x/y belong on the
        // instance side only. anchors.fill: parent likewise belongs on the
        // instance — putting it on the component root forces every instance to
        // fill its parent regardless of x/y/width/height set on the instance
        // side, breaking the reusable-component contract. The instance still
        // receives anchors.fill from outputBase below when its source rect is
        // empty.
        component.properties.remove("x");
        component.properties.remove("y");
        // Strip every anchor-* property from the component root: the
        // instance side decides positioning, never the master.
        const auto anchorKeys = component.properties.keys();
        for (const auto &k : anchorKeys) {
            if (k.startsWith(u"anchors."_s))
                component.properties.remove(k);
        }
        adjustComponentRoot(component, index);
        if (!saveTo(hint.componentName + ".ui", &component, i, x))
            return false;

        Element element;
        element.type = hint.componentName;
        element.id = id;
        if (!id.isEmpty())
            exports->insert(id);
        outputBase(index, &element, imports);
        if (!hint.visible || (item && !item->isVisible() && !hint.properties.contains("visible"_L1)))
            element.properties.insert("visible", false);
        parent->children.append(element);
        break;
                            }
    case QPsdExporterTreeItemModel::ExportHint::Merged:
        // No Native Button names this layer as its source (isMergedSource()
        // above), so it gets no element. A hidden one would paint nothing.
        if (hint.visible && item->isVisible())
            reportUnsupported(item, u"merged export hint"_s);
        return true;
    case QPsdExporterTreeItemModel::ExportHint::Skip:
        return true;
    }

    return true;
}

namespace {
// Photoshop draws text with grayscale antialiasing. Qt Quick's native glyph
// rendering (Text.NativeRendering, and every Text when distance fields are
// disabled) takes subpixel (LCD) antialiasing from the system font
// configuration instead, which tints each glyph edge with color fringes
// that are not in the design. A Text with any style but Text.Normal has its
// glyphs rasterized as 8-bit grayscale coverage; Text.Raised with a
// transparent style color adds nothing visible. Texts that already have a
// style keep it.
void useGrayscaleTextAntialiasing(QPsdQmlExporterPlugin::Element *element)
{
    if (element->type == "Text"_L1 && !element->properties.contains("style"_L1)) {
        element->properties.insert("style", "Text.Raised"_L1);
        element->properties.insert("styleColor", "\"transparent\""_L1);
    }
    // Photoshop does not hint its glyphs: hinting changes their shapes and
    // advances
    if (element->type == "Text"_L1)
        element->properties.insert("font.hintingPreference", "Font.PreferNoHinting"_L1);
    for (auto &child : element->children)
        useGrayscaleTextAntialiasing(&child);
    for (auto &layer : element->layers)
        useGrayscaleTextAntialiasing(&layer);
}
} // namespace

bool QPsdQmlExporterPlugin::saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const
{
    if (imports.contains("QtQuick.Controls"_L1))
        m_usedControls = true;

    // Qt for MCUs (no font.family) has no Text.style
    if (supportsFontFamily())
        useGrayscaleTextAntialiasing(element);

    QFile file(dir.absoluteFilePath(baseName + ".qml"));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QTextStream out(&file);

    writeLicenseHeader(out);

    auto imporList = QList<QString>(imports.begin(), imports.end());
    std::sort(imporList.begin(), imporList.end(), [](const QString &a, const QString &b) {
        const auto ia = a.indexOf(".");
        const auto ib = b.indexOf(".");
        if (ia != ib)
            return ia < ib;
        return a < b;
    });
    for (const auto &import : imporList) {
        out << "import " << import << "\n";
    }

    out << "\n";

    std::function<bool(Element *, int)> traverseElement;
    traverseElement = [&](Element *element, int level) -> bool {
        if (element->type.trimmed().isEmpty()) {
            for (auto &child : element->children) {
                if (!traverseElement(&child, level))
                    return false;
            }
            return true;
        }

        // apply layers recursively
        auto layers = element->layers;
        std::function<void(Element *)> apply;
        apply = [&](Element *parent) {
            if (layers.isEmpty())
                return;
            auto layer = layers.takeFirst();
            if (layer.type.trimmed().isEmpty()) {
                apply(parent);
                return;
            }
            // Extract inline maskSource from layer effect and promote to a separate
            // child of the parent with visible:false + layer.enabled:true + unique id.
            // Inline maskSource inside layer.effect doesn't render as a texture;
            // it must be a scene graph item referenced by id.
            for (int i = layer.children.size() - 1; i >= 0; i--) {
                auto &child = layer.children[i];
                if (child.type.startsWith("maskSource:"_L1)) {
                    const auto maskId = u"_mask_%1"_s.arg(m_blendCounter++);
                    // Create the mask item as a child of parent
                    Element maskItem;
                    maskItem.id = maskId;
                    // "maskSource: Rectangle" → "Rectangle"
                    maskItem.type = child.type.mid(child.type.indexOf(':'_L1) + 2);
                    maskItem.properties = child.properties;
                    maskItem.children = child.children;
                    maskItem.properties.insert("visible"_L1, false);
                    maskItem.properties.insert("layer.enabled"_L1, true);
                    parent->children.prepend(maskItem);
                    // Replace inline child with id reference property
                    layer.properties.insert("maskSource"_L1, maskId);
                    layer.children.removeAt(i);
                }
            }
            layer.type = "layer.effect: " + layer.type;
            // (a binding set by applyInnerGlow() or applyInnerShadows() stays)
            if (!parent->properties.contains("layer.enabled"_L1))
                parent->properties.insert("layer.enabled", true);
            apply(&layer);
            parent->children.append(layer);

        };
        // Special case
        if (
            (element->type == "Button" || element->type == "Button_Highlighted")
            && (!element->layers.isEmpty() && element->layers.first().type.endsWith("Gradient"))
            ) {
            auto gradient = element->layers.takeFirst();
            gradient.type = "background: " + gradient.type;
            element->children.append(gradient);
        }
        apply(element);

        out << QByteArray(level * 4, ' ') << element->type << " {\n";
        level++;
        if (!element->id.isEmpty())
            out << QByteArray(level * 4, ' ') << "id: " << element->id << "\n";

        auto keys = element->properties.keys();
        std::sort(keys.begin(), keys.end(), std::less<QString>());
        for (const auto &key : keys) {
            QString valueAsText;
            const auto value = element->properties.value(key);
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
            case QMetaType::QPointF:
                valueAsText = QString("Qt.point(%1, %2)").arg(value.toPointF().x()).arg(value.toPointF().y());
                break;
            default:
                qFatal() << value.typeName() << "is not supported";
            }
            out << QByteArray(level * 4, ' ') << key << ": " << valueAsText << "\n";
        }

        if (level == 1) {
            auto keys = exports.values();
            std::sort(keys.begin(), keys.end(), std::less<QString>());
            for (const auto &key : keys) {
                out << QByteArray(level * 4, ' ') << "property alias " << key << ": " << key << "\n";
            }
        }

        for (auto &child : element->children) {
            if (!traverseElement(&child, level))
                return false;
        }
        level--;
        out << QByteArray(level * 4, ' ') << "}\n";
        return true;
    };
    return traverseElement(element, 0);
}

QT_END_NAMESPACE

