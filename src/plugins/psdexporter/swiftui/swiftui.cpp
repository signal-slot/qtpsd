// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtPsdExporter/qpsdimagestore.h>

#include <QtCore/QCborMap>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>

#include <cmath>
#include <optional>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonArray>

#include <QtGui/QBrush>
#include <QtGui/QPen>

#include <QtPsdGui/QPsdBorder>

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/qpsdbevleffect.h>
#include <QtPsdCore/qpsdblend.h>
#include <QtPsdCore/qpsdiglweffect.h>
#include <QtPsdCore/qpsdoglweffect.h>
#include <QtPsdCore/qpsdshadoweffect.h>
#include <QtPsdCore/qpsdvectorstrokecontentsetting.h>
#include <QtPsdGui/QPsdAdjustmentLayerItem>

QT_BEGIN_NAMESPACE

// What SwiftUI cannot express, or what this exporter does not emit, stays
// unsupported: the layer keeps its native view (Text, shape, Image, Group)
// and only the attribute is left out and reported (reportUnsupported, see
// reportOmissions()). Nothing is rasterized to stand in for it.

namespace {

// One enabled layer effect of a layer
enum class SwiftUIEffect {
    DropShadow, InnerShadow, OuterGlow, InnerGlow, BevelEmboss, Satin,
    ColorOverlay, GradientOverlay, PatternOverlay, Stroke,
};

QString swiftUIEffectName(SwiftUIEffect effect)
{
    switch (effect) {
    case SwiftUIEffect::DropShadow: return u"drop shadow effect"_s;
    case SwiftUIEffect::InnerShadow: return u"inner shadow effect"_s;
    case SwiftUIEffect::OuterGlow: return u"outer glow effect"_s;
    case SwiftUIEffect::InnerGlow: return u"inner glow effect"_s;
    case SwiftUIEffect::BevelEmboss: return u"bevel and emboss effect"_s;
    case SwiftUIEffect::Satin: return u"satin effect"_s;
    case SwiftUIEffect::ColorOverlay: return u"color overlay effect"_s;
    case SwiftUIEffect::GradientOverlay: return u"gradient overlay effect"_s;
    case SwiftUIEffect::PatternOverlay: return u"pattern overlay effect"_s;
    case SwiftUIEffect::Stroke: return u"stroke effect"_s;
    }
    return {};
}

// The descriptor of the layer effects (lmfx, else lfx2), empty without one
QHash<QByteArray, QVariant> swiftUIEffectsDescriptor(const QPsdAbstractLayerItem *item)
{
    const auto info = item->record().additionalLayerInformation();
    for (const char *key : { "lmfx", "lfx2" }) {
        if (info.contains(key)) {
            const QVariant v = info.value(key);
            if (v.canConvert<QPsdDescriptor>())
                return v.value<QPsdDescriptor>().data();
            return {};
        }
    }
    return {};
}

// The enabled layer effects (lmfx, lfx2 or the legacy lrFX), each kind once,
// in Photoshop's panel order. The parsed effect values of the layer item are
// added too, for layers that do not come from a PSD file.
QList<SwiftUIEffect> swiftUILayerEffects(const QPsdAbstractLayerItem *item)
{
    QList<SwiftUIEffect> ret;
    if (!item)
        return ret;
    const auto add = [&ret](SwiftUIEffect e) {
        if (!ret.contains(e))
            ret.append(e);
    };
    const auto info = item->record().additionalLayerInformation();
    const bool hasDescriptor = info.contains("lmfx") || info.contains("lfx2");
    bool effectsVisible = true;
    if (hasDescriptor) {
        const auto fx = swiftUIEffectsDescriptor(item);
        effectsVisible = fx.value("masterFXSwitch", true).toBool();
        if (info.contains("lmfx") && info.contains("lfx2")) {
            const QVariant l = info.value("lfx2");
            if (l.canConvert<QPsdDescriptor>()
                && !l.value<QPsdDescriptor>().data().value("masterFXSwitch", true).toBool())
                effectsVisible = false;
        }
        struct Kind {
            const char *single;
            const char *multi;
            SwiftUIEffect effect;
            bool enabledByDefault;
        };
        static const Kind kinds[] = {
            { "DrSh", "dropShadowMulti", SwiftUIEffect::DropShadow, true },
            { "IrSh", "innerShadowMulti", SwiftUIEffect::InnerShadow, false },
            { "OrGl", nullptr, SwiftUIEffect::OuterGlow, false },
            { "IrGl", nullptr, SwiftUIEffect::InnerGlow, false },
            { "ebbl", nullptr, SwiftUIEffect::BevelEmboss, false },
            { "ChFX", nullptr, SwiftUIEffect::Satin, false },
            { "SoFi", "solidFillMulti", SwiftUIEffect::ColorOverlay, false },
            { "GrFl", "gradientFillMulti", SwiftUIEffect::GradientOverlay, false },
            { "patternFill", nullptr, SwiftUIEffect::PatternOverlay, false },
            { "FrFX", "frameFXMulti", SwiftUIEffect::Stroke, false },
        };
        if (effectsVisible) {
            for (const auto &kind : kinds) {
                QList<QHash<QByteArray, QVariant>> descriptors;
                if (kind.multi && fx.contains(kind.multi)) {
                    for (const auto &d : fx.value(kind.multi).toList()) {
                        if (d.canConvert<QPsdDescriptor>())
                            descriptors.append(d.value<QPsdDescriptor>().data());
                    }
                }
                if (descriptors.isEmpty() && fx.contains(kind.single)) {
                    const QVariant d = fx.value(kind.single);
                    if (d.canConvert<QPsdDescriptor>())
                        descriptors.append(d.value<QPsdDescriptor>().data());
                }
                for (const auto &data : descriptors) {
                    if (data.value("enab", kind.enabledByDefault).toBool())
                        add(kind.effect);
                }
            }
        }
    }
    if (!effectsVisible)
        return ret;
    // The legacy lrFX effects count only without lfx2/lmfx, which supersede them
    if (!hasDescriptor) {
        for (const QVariant &v : item->effects()) {
            if (v.metaType() == QMetaType::fromType<QPsdShadowEffect>()) {
                const auto e = v.value<QPsdShadowEffect>();
                if (e.isEnabled())
                    add(e.type() == QPsdAbstractEffect::InnerShadow ? SwiftUIEffect::InnerShadow : SwiftUIEffect::DropShadow);
            } else if (v.metaType() == QMetaType::fromType<QPsdIglwEffect>()) {
                if (v.value<QPsdIglwEffect>().isEnabled())
                    add(SwiftUIEffect::InnerGlow);
            } else if (v.metaType() == QMetaType::fromType<QPsdOglwEffect>()) {
                if (v.value<QPsdOglwEffect>().isEnabled())
                    add(SwiftUIEffect::OuterGlow);
            } else if (v.metaType() == QMetaType::fromType<QPsdBevlEffect>()) {
                if (v.value<QPsdBevlEffect>().isEnabled())
                    add(SwiftUIEffect::BevelEmboss);
            } else if (v.metaType() == QMetaType::fromType<QPsdSofiEffect>()) {
                if (v.value<QPsdSofiEffect>().isEnabled())
                    add(SwiftUIEffect::ColorOverlay);
            }
        }
    }
    if (!item->dropShadow().isEmpty())
        add(SwiftUIEffect::DropShadow);
    if (!item->innerShadow().isEmpty())
        add(SwiftUIEffect::InnerShadow);
    if (!item->innerGlow().isEmpty())
        add(SwiftUIEffect::InnerGlow);
    if (!item->satin().isEmpty())
        add(SwiftUIEffect::Satin);
    if (item->hasGradientOverlay())
        add(SwiftUIEffect::GradientOverlay);
    if (item->patternFill())
        add(SwiftUIEffect::PatternOverlay);
    if (!item->borders().isEmpty())
        add(SwiftUIEffect::Stroke);
    return ret;
}

// The Photoshop gradient type key (Lnr , Rdl , Angl, Rflc, Dmnd) of the
// gradient overlay effect, empty without one
QByteArray swiftUIGradientOverlayType(const QPsdAbstractLayerItem *item)
{
    const auto fx = swiftUIEffectsDescriptor(item);
    QVariant grfl = fx.value("GrFl");
    if (fx.contains("gradientFillMulti")) {
        const auto list = fx.value("gradientFillMulti").toList();
        if (!list.isEmpty())
            grfl = list.first();
    }
    if (!grfl.canConvert<QPsdDescriptor>())
        return {};
    return grfl.value<QPsdDescriptor>().data().value("Type").value<QPsdEnum>().value();
}

// The Photoshop gradient type key of a shape's gradient fill (vscg or GdFl),
// empty when the fill is not a gradient
QByteArray swiftUIFillGradientType(const QPsdShapeLayerItem *shape)
{
    const auto info = shape->record().additionalLayerInformation();
    if (info.contains("vscg")) {
        const auto vscg = info.value("vscg").value<QPsdVectorStrokeContentSetting>();
        if (vscg.type() != QPsdVectorStrokeContentSetting::GradientFill)
            return {};
        switch (vscg.gradientType()) {
        case QPsdVectorStrokeContentSetting::Linear: return "Lnr ";
        case QPsdVectorStrokeContentSetting::Radial: return "Rdl ";
        case QPsdVectorStrokeContentSetting::Angle: return "Angl";
        case QPsdVectorStrokeContentSetting::Reflected: return "Rflc";
        case QPsdVectorStrokeContentSetting::Diamond: return "Dmnd";
        }
        return {};
    }
    if (info.contains("GdFl")) {
        const QVariant v = info.value("GdFl");
        if (v.canConvert<QPsdDescriptor>())
            return v.value<QPsdDescriptor>().data().value("Type").value<QPsdEnum>().value();
    }
    return {};
}

// "diamond", "angle", ... for a Photoshop gradient type key; empty if unknown
QString swiftUIGradientKindName(const QByteArray &type)
{
    if (type == "Lnr ") return u"linear"_s;
    if (type == "Rdl ") return u"radial"_s;
    if (type == "Angl") return u"angle"_s;
    if (type == "Rflc") return u"reflected"_s;
    if (type == "Dmnd") return u"diamond"_s;
    return {};
}

// The SwiftUI BlendMode of a Photoshop blend mode, empty when SwiftUI has
// none (or the mode is Normal / Pass Through)
QString swiftUIBlendMode(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::Darken: return u".darken"_s;
    case QPsdBlend::Multiply: return u".multiply"_s;
    case QPsdBlend::ColorBurn: return u".colorBurn"_s;
    case QPsdBlend::LinearBurn: return u".plusDarker"_s;   // max(0, S + D - 1)
    case QPsdBlend::Lighten: return u".lighten"_s;
    case QPsdBlend::Screen: return u".screen"_s;
    case QPsdBlend::ColorDodge: return u".colorDodge"_s;
    case QPsdBlend::LinearDodge: return u".plusLighter"_s; // min(1, S + D)
    case QPsdBlend::Overlay: return u".overlay"_s;
    case QPsdBlend::SoftLight: return u".softLight"_s;
    case QPsdBlend::HardLight: return u".hardLight"_s;
    case QPsdBlend::Difference: return u".difference"_s;
    case QPsdBlend::Exclusion: return u".exclusion"_s;
    case QPsdBlend::Hue: return u".hue"_s;
    case QPsdBlend::Saturation: return u".saturation"_s;
    case QPsdBlend::Color: return u".color"_s;
    case QPsdBlend::Luminosity: return u".luminosity"_s;
    default: break;
    }
    return {};
}

bool swiftUIIsPlainBlend(QPsdBlend::Mode mode)
{
    return mode == QPsdBlend::Normal || mode == QPsdBlend::PassThrough || mode == QPsdBlend::Invalid;
}

// Photoshop's name of a blend mode, as in its Layers panel
QString swiftUIBlendName(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::Dissolve: return u"Dissolve"_s;
    case QPsdBlend::Darken: return u"Darken"_s;
    case QPsdBlend::Multiply: return u"Multiply"_s;
    case QPsdBlend::ColorBurn: return u"Color Burn"_s;
    case QPsdBlend::LinearBurn: return u"Linear Burn"_s;
    case QPsdBlend::DarkerColor: return u"Darker Color"_s;
    case QPsdBlend::Lighten: return u"Lighten"_s;
    case QPsdBlend::Screen: return u"Screen"_s;
    case QPsdBlend::ColorDodge: return u"Color Dodge"_s;
    case QPsdBlend::LinearDodge: return u"Linear Dodge"_s;
    case QPsdBlend::LighterColor: return u"Lighter Color"_s;
    case QPsdBlend::Overlay: return u"Overlay"_s;
    case QPsdBlend::SoftLight: return u"Soft Light"_s;
    case QPsdBlend::HardLight: return u"Hard Light"_s;
    case QPsdBlend::VividLight: return u"Vivid Light"_s;
    case QPsdBlend::LinearLight: return u"Linear Light"_s;
    case QPsdBlend::PinLight: return u"Pin Light"_s;
    case QPsdBlend::HardMix: return u"Hard Mix"_s;
    case QPsdBlend::Difference: return u"Difference"_s;
    case QPsdBlend::Exclusion: return u"Exclusion"_s;
    case QPsdBlend::Subtract: return u"Subtract"_s;
    case QPsdBlend::Divide: return u"Divide"_s;
    case QPsdBlend::Hue: return u"Hue"_s;
    case QPsdBlend::Saturation: return u"Saturation"_s;
    case QPsdBlend::Color: return u"Color"_s;
    case QPsdBlend::Luminosity: return u"Luminosity"_s;
    default: break;
    }
    return QString::fromLatin1(QPsdBlend::toKey(mode)).trimmed();
}

// The blend mode of a group comes from its section divider
QPsdBlend::Mode swiftUIGroupBlendMode(const QPsdAbstractLayerItem *item)
{
    const auto ali = item->record().additionalLayerInformation();
    for (const QByteArray &key : { QByteArray("lsdk"), QByteArray("lsct") }) {
        if (ali.contains(key)) {
            const auto mode = ali.value(key).value<QPsdSectionDividerSetting>().key();
            if (mode != QPsdBlend::Invalid)
                return mode;
        }
    }
    return item->record().blendMode();
}

// Photoshop's name of an adjustment layer kind (additional layer information key)
QString swiftUIAdjustmentName(const QByteArray &key)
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
    if (it != names.constEnd())
        return *it;
    return QString::fromLatin1(key).trimmed();
}

// The stroke effect of an image layer outputImage() draws as an overlay
// border: the top-most enabled one, filled with one colour
bool swiftUIDrawsImageBorder(const QPsdAbstractLayerItem *item)
{
    if (!item || item->type() != QPsdAbstractLayerItem::Image)
        return false;
    const auto *border = item->border();
    return border && border->isEnable() && border->fillType() == QPsdBorder::Solid;
}

} // namespace

class QPsdExporterSwiftUIPlugin : public QPsdExporterPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdExporterFactoryInterface" FILE "swiftui.json")
public:
    int priority() const override { return 50; }
    QIcon icon() const override {
        return QIcon(":/swiftui/swiftui.png");
    }
    QString name() const override {
        return tr("&SwiftUI");
    }
    ExportType exportType() const override { return QPsdExporterPlugin::Directory; }

    bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const override;

private:
    struct Element {
        QString type;
        QString id;
        QVariantHash properties;
        QList<Element> children;
        QStringList modifiers;
    };

    mutable QDir assetsDir;

    using ImportData = QSet<QString>;
    using ExportData = QSet<QString>;

    static QByteArray indentString(int level);
    static QString colorValue(const QColor &color);
    static QString sanitizeImageName(const QString &name, const QByteArray &uniqueId = {});

    bool saveImageAsset(const QString &name, const QImage &image) const;

    bool outputRect(const QRectF &rect, Element *element, bool skipEmpty = false) const;
    bool outputBase(const QModelIndex &index, Element *element, ImportData *imports, QRect rectBounds = {}) const;
    bool outputFolder(const QModelIndex &folderIndex, Element *element, ImportData *imports, ExportData *exports) const;
    bool outputText(const QModelIndex &textIndex, Element *element, ImportData *imports) const;
    bool outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports) const;
    bool outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const;
    bool outputPath(const QPainterPath &path, Element *element) const;
    bool outputGradient(const QPsdAbstractLayerItem *item, const QGradient *gradient, const QRectF &rect, Element *element) const;
    void outputShapeFill(const QPsdShapeLayerItem *shape, const QRectF &rect, Element *element) const;
    void outputShapeStroke(const QPsdShapeLayerItem *shape, Element *element) const;
    // The gradient overlay of a shape layer that outputShapeFill() draws as
    // the fill, or nullptr
    static const QGradient *drawnGradientOverlay(const QPsdShapeLayerItem *shape);
    // drawn: false when the layer's own content is not emitted
    void reportOmissions(const QModelIndex &index, bool drawn = true) const;
    void reportUndrawnContent(const QModelIndex &index) const;
    void reportUndrawnChildren(const QModelIndex &index) const;
    // Button sources whose omissions are reported, once per export
    mutable QSet<QPersistentModelIndex> reportedSources;
    void reportTextOmissions(const QPsdTextLayerItem *text) const;
    QString trackingModifier(const QPsdTextLayerItem::Run &run) const;

    bool traverseTree(const QModelIndex &index, Element *parent, ImportData *imports, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload = std::nullopt) const;

    bool traverseElement(QTextStream &out, const Element *element, int level) const;
    bool saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const;
};

QByteArray QPsdExporterSwiftUIPlugin::indentString(int level)
{
    return QByteArray(level * 4, ' ');
}

QString QPsdExporterSwiftUIPlugin::colorValue(const QColor &color)
{
    if (color.alpha() == 255) {
        return u"Color(red: %1, green: %2, blue: %3)"_s
            .arg(color.redF(), 0, 'f', 3)
            .arg(color.greenF(), 0, 'f', 3)
            .arg(color.blueF(), 0, 'f', 3);
    } else {
        return u"Color(red: %1, green: %2, blue: %3, opacity: %4)"_s
            .arg(color.redF(), 0, 'f', 3)
            .arg(color.greenF(), 0, 'f', 3)
            .arg(color.blueF(), 0, 'f', 3)
            .arg(color.alphaF(), 0, 'f', 3);
    }
}

QString QPsdExporterSwiftUIPlugin::sanitizeImageName(const QString &name, const QByteArray &uniqueId)
{
    QString sanitized = name;
    sanitized.replace(QRegularExpression("[^a-zA-Z0-9_]"), "_");
    if (!sanitized.isEmpty() && sanitized[0].isDigit()) {
        sanitized.prepend('_');
    }
    if (sanitized != name) {
        QByteArray hashInput = name.toUtf8();
        if (!uniqueId.isEmpty())
            hashInput += uniqueId;
        sanitized = QString::fromLatin1(QCryptographicHash::hash(hashInput, QCryptographicHash::Sha256).toHex().left(16));
    }
    return sanitized;
}

bool QPsdExporterSwiftUIPlugin::saveImageAsset(const QString &name, const QImage &image) const
{
    QString sanitizedName = sanitizeImageName(name);
    QString imagesetPath = assetsDir.absoluteFilePath(u"%1.imageset"_s.arg(sanitizedName));
    QDir imagesetDir(imagesetPath);
    if (!imagesetDir.exists()) {
        imagesetDir.mkpath(".");
    }

    // Save 1x image
    QString imagePath = imagesetDir.absoluteFilePath(u"%1.png"_s.arg(sanitizedName));
    if (!image.save(imagePath, "PNG")) {
        return false;
    }

    // Create Contents.json
    QJsonObject contents;
    QJsonArray images;

    QJsonObject image1x;
    image1x["filename"] = u"%1.png"_s.arg(sanitizedName);
    image1x["idiom"] = "universal";
    image1x["scale"] = "1x";
    images.append(image1x);

    QJsonObject image2x;
    image2x["idiom"] = "universal";
    image2x["scale"] = "2x";
    images.append(image2x);

    QJsonObject image3x;
    image3x["idiom"] = "universal";
    image3x["scale"] = "3x";
    images.append(image3x);

    contents["images"] = images;

    QJsonObject info;
    info["author"] = "xcode";
    info["version"] = 1;
    contents["info"] = info;

    QFile contentsFile(imagesetDir.absoluteFilePath("Contents.json"));
    if (!contentsFile.open(QIODevice::WriteOnly)) {
        return false;
    }
    contentsFile.write(QJsonDocument(contents).toJson());
    contentsFile.close();

    return true;
}

bool QPsdExporterSwiftUIPlugin::outputRect(const QRectF &rect, Element *element, bool skipEmpty) const
{
    element->properties.insert("x", rect.x() * horizontalScale);
    element->properties.insert("y", rect.y() * verticalScale);
    if (rect.isEmpty() && skipEmpty)
        return true;
    element->properties.insert("width", rect.width() * horizontalScale);
    element->properties.insert("height", rect.height() * verticalScale);
    return true;
}

bool QPsdExporterSwiftUIPlugin::outputBase(const QModelIndex &index, Element *element, ImportData *imports, QRect rectBounds) const
{
    Q_UNUSED(imports);
    QRect rect = computeBaseRect(index, rectBounds);

    outputRect(rect, element, true);

    const auto *item = model()->layerItem(index);
    if (auto opac = displayOpacity(item))
        element->modifiers.append(u".opacity(%1)"_s.arg(*opac, 0, 'f', 2));

    // A layer blend mode SwiftUI has (the others are reported by
    // reportOmissions()). A Group passes its modifiers on to each child, so
    // a group blend mode is not emitted.
    if (item && item->type() != QPsdAbstractLayerItem::Folder) {
        if (const QString mode = swiftUIBlendMode(item->record().blendMode()); !mode.isEmpty())
            element->modifiers.append(u".blendMode(%1)"_s.arg(mode));
    }

    return true;
}

bool QPsdExporterSwiftUIPlugin::outputFolder(const QModelIndex &folderIndex, Element *element, ImportData *imports, ExportData *exports) const
{
    const auto *folder = dynamic_cast<const QPsdFolderLayerItem *>(model()->layerItem(folderIndex));
    element->type = "Group";

    if (!outputBase(folderIndex, element, imports))
        return false;

    if (folder->artboardRect().isValid() && folder->artboardBackground() != Qt::transparent) {
        Element background;
        background.type = "Rectangle";
        background.modifiers.append(u".fill(%1)"_s.arg(colorValue(folder->artboardBackground())));
        QRect bgRect(QPoint(0, 0), folder->artboardRect().size());
        outputRect(bgRect, &background);
        // Calculate center position relative to folder (not absolute)
        qreal centerX = (folder->artboardRect().width() / 2.0) * horizontalScale;
        qreal centerY = (folder->artboardRect().height() / 2.0) * verticalScale;
        background.modifiers.append(u".frame(width: %1, height: %2)"_s
            .arg(folder->artboardRect().width() * horizontalScale, 0, 'f', 1)
            .arg(folder->artboardRect().height() * verticalScale, 0, 'f', 1));
        background.modifiers.append(u".position(x: %1, y: %2)"_s.arg(centerX, 0, 'f', 1).arg(centerY, 0, 'f', 1));
        element->children.append(background);
    }

    for (int i = model()->rowCount(folderIndex) - 1; i >= 0; i--) {
        QModelIndex childIndex = model()->index(i, 0, folderIndex);
        if (!traverseTree(childIndex, element, imports, exports, std::nullopt))
            return false;
    }

    return true;
}

// Photoshop's tracking as SwiftUI's .tracking (points between glyphs)
QString QPsdExporterSwiftUIPlugin::trackingModifier(const QPsdTextLayerItem::Run &run) const
{
    if (run.font.letterSpacingType() != QFont::AbsoluteSpacing)
        return {};
    qreal spacing = run.font.letterSpacing();
    // Photoshop's tracking is a whole number of 1/1000 em; QFont keeps the
    // spacing in 1/64 pixel, so snap to that (7.2, not 7.1875)
    const qreal fontSize = run.font.pointSizeF();
    if (fontSize > 0)
        spacing = std::round(spacing / fontSize * 1000.0) * fontSize / 1000.0;
    if (qAbs(spacing) <= 0.01)
        return {};
    return u".tracking(%1)"_s.arg(spacing * fontScaleFactor, 0, 'f', 2);
}

bool QPsdExporterSwiftUIPlugin::outputText(const QModelIndex &textIndex, Element *element, ImportData *imports) const
{
    Q_UNUSED(imports);
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    const auto runs = text->runs();

    QRect rect = computeTextBounds(text);

    if (runs.size() == 1) {
        const auto run = runs.first();
        element->type = "Text";
        element->properties.insert("content", run.text.trimmed().replace("\n", "\\n").replace("\"", "\\\""));

        // Font modifier
        // Small caps is a Font variant (Font.smallCaps())
        element->modifiers.append(u".font(.custom(\"%1\", size: %2)%3)"_s
            .arg(run.font.family())
            .arg(qRound(run.font.pointSizeF() * fontScaleFactor))
            .arg(run.fontCaps == 1 ? ".smallCaps()"_L1 : ""_L1));
        if (const QString tracking = trackingModifier(run); !tracking.isEmpty())
            element->modifiers.append(tracking);

        // Color modifier
        element->modifiers.append(u".foregroundStyle(%1)"_s.arg(colorValue(run.color)));

        {
            const auto hAlign = horizontalAlignmentString(run.alignment, {".leading"_L1, ".trailing"_L1, ".center"_L1, {}});
            if (!hAlign.isEmpty())
                element->modifiers.append(u".multilineTextAlignment(%1)"_s.arg(hAlign));
        }

        if (run.font.bold() || run.fauxBold)
            element->modifiers.append(".fontWeight(.bold)");
        if (run.font.italic() || run.fauxItalic)
            element->modifiers.append(".italic()");
        if (run.underline)
            element->modifiers.append(".underline()");
        if (run.strikethrough)
            element->modifiers.append(".strikethrough()");
        if (run.fontCaps == 2)
            element->modifiers.append(".textCase(.uppercase)");
    } else {
        // Multiple runs - use VStack with HStack
        element->type = "VStack";
        element->properties.insert("alignment", ".leading");
        element->properties.insert("spacing", 0);

        Element currentHStack;
        currentHStack.type = "HStack";
        currentHStack.properties.insert("spacing", 0);

        for (const auto &run : runs) {
            const auto texts = run.text.trimmed().split("\n");
            bool first = true;
            for (const auto &textLine : texts) {
                if (first) {
                    first = false;
                } else {
                    if (!currentHStack.children.isEmpty()) {
                        element->children.append(currentHStack);
                    }
                    currentHStack.children.clear();
                }

                Element textElement;
                textElement.type = "Text";
                textElement.properties.insert("content", QString(textLine).replace("\"", "\\\""));
                textElement.modifiers.append(u".font(.custom(\"%1\", size: %2)%3)"_s
                    .arg(run.font.family())
                    .arg(qRound(run.font.pointSizeF() * fontScaleFactor))
                    .arg(run.fontCaps == 1 ? ".smallCaps()"_L1 : ""_L1));
                if (const QString tracking = trackingModifier(run); !tracking.isEmpty())
                    textElement.modifiers.append(tracking);
                textElement.modifiers.append(u".foregroundStyle(%1)"_s.arg(colorValue(run.color)));

                if (run.font.bold() || run.fauxBold)
                    textElement.modifiers.append(".fontWeight(.bold)");
                if (run.font.italic() || run.fauxItalic)
                    textElement.modifiers.append(".italic()");
                if (run.underline)
                    textElement.modifiers.append(".underline()");
                if (run.strikethrough)
                    textElement.modifiers.append(".strikethrough()");
                if (run.fontCaps == 2)
                    textElement.modifiers.append(".textCase(.uppercase)");

                currentHStack.children.append(textElement);
            }
        }
        if (!currentHStack.children.isEmpty()) {
            element->children.append(currentHStack);
        }
    }

    // Position using center coordinates
    qreal centerX = (rect.x() + rect.width() / 2.0) * horizontalScale;
    qreal centerY = (rect.y() + rect.height() / 2.0) * verticalScale;
    element->modifiers.append(u".frame(width: %1, height: %2)"_s
        .arg(rect.width() * horizontalScale, 0, 'f', 1)
        .arg(rect.height() * verticalScale, 0, 'f', 1));
    element->modifiers.append(u".position(x: %1, y: %2)"_s.arg(centerX, 0, 'f', 1).arg(centerY, 0, 'f', 1));

    if (!outputBase(textIndex, element, imports, rect))
        return false;

    return true;
}

bool QPsdExporterSwiftUIPlugin::outputGradient(const QPsdAbstractLayerItem *item, const QGradient *gradient, const QRectF &rect, Element *element) const
{
    Q_UNUSED(rect);
    switch (gradient->type()) {
    case QGradient::LinearGradient: {
        const QLinearGradient *linear = static_cast<const QLinearGradient*>(gradient);

        QStringList colors;
        for (const auto &stop : linear->stops()) {
            colors.append(colorValue(stop.second));
        }

        // Calculate gradient direction
        QPointF start = linear->start();
        QPointF end = linear->finalStop();

        QString startPoint, endPoint;
        // Normalize to unit points
        if (qFuzzyCompare(start.y(), end.y())) {
            // Horizontal gradient
            if (start.x() < end.x()) {
                startPoint = ".leading";
                endPoint = ".trailing";
            } else {
                startPoint = ".trailing";
                endPoint = ".leading";
            }
        } else if (qFuzzyCompare(start.x(), end.x())) {
            // Vertical gradient
            if (start.y() < end.y()) {
                startPoint = ".top";
                endPoint = ".bottom";
            } else {
                startPoint = ".bottom";
                endPoint = ".top";
            }
        } else {
            // Diagonal - use UnitPoint
            startPoint = u"UnitPoint(x: %1, y: %2)"_s
                .arg(start.x() / rect.width(), 0, 'f', 2)
                .arg(start.y() / rect.height(), 0, 'f', 2);
            endPoint = u"UnitPoint(x: %1, y: %2)"_s
                .arg(end.x() / rect.width(), 0, 'f', 2)
                .arg(end.y() / rect.height(), 0, 'f', 2);
        }

        element->modifiers.append(u".fill(LinearGradient(colors: [%1], startPoint: %2, endPoint: %3))"_s
            .arg(colors.join(", "), startPoint, endPoint));
        break;
    }
    case QGradient::RadialGradient: {
        const QRadialGradient *radial = static_cast<const QRadialGradient*>(gradient);

        QStringList colors;
        for (const auto &stop : radial->stops()) {
            colors.append(colorValue(stop.second));
        }

        element->modifiers.append(u".fill(RadialGradient(colors: [%1], center: UnitPoint(x: %2, y: %3), startRadius: %4, endRadius: %5))"_s
            .arg(colors.join(", "))
            .arg(radial->center().x() / rect.width(), 0, 'f', 2)
            .arg(radial->center().y() / rect.height(), 0, 'f', 2)
            .arg(radial->focalRadius() * unitScale, 0, 'f', 1)
            .arg(radial->radius() * unitScale, 0, 'f', 1));
        break;
    }
    case QGradient::ConicalGradient: {
        const QConicalGradient *conical = static_cast<const QConicalGradient*>(gradient);

        QStringList colors;
        for (const auto &stop : conical->stops()) {
            colors.append(colorValue(stop.second));
        }

        element->modifiers.append(u".fill(AngularGradient(colors: [%1], center: UnitPoint(x: %2, y: %3), startAngle: .degrees(%4), endAngle: .degrees(%5)))"_s
            .arg(colors.join(", "))
            .arg(conical->center().x() / rect.width(), 0, 'f', 2)
            .arg(conical->center().y() / rect.height(), 0, 'f', 2)
            .arg(conical->angle(), 0, 'f', 1)
            .arg(conical->angle() + 360.0, 0, 'f', 1));
        break;
    }
    default:
        reportUnsupported(item, u"gradient fill"_s);
        return false;
    }
    return true;
}

bool QPsdExporterSwiftUIPlugin::outputPath(const QPainterPath &path, Element *element) const
{
    QStringList pathCommands;
    const auto commands = pathToCommands(path, horizontalScale, verticalScale);
    for (const auto &cmd : commands) {
        switch (cmd.type) {
        case PathCommand::MoveTo:
            pathCommands.append(u"path.move(to: CGPoint(x: %1, y: %2))"_s
                .arg(cmd.x, 0, 'f', 1).arg(cmd.y, 0, 'f', 1));
            break;
        case PathCommand::LineTo:
            pathCommands.append(u"path.addLine(to: CGPoint(x: %1, y: %2))"_s
                .arg(cmd.x, 0, 'f', 1).arg(cmd.y, 0, 'f', 1));
            break;
        case PathCommand::CubicTo:
            pathCommands.append(u"path.addCurve(to: CGPoint(x: %1, y: %2), control1: CGPoint(x: %3, y: %4), control2: CGPoint(x: %5, y: %6))"_s
                .arg(cmd.x, 0, 'f', 1).arg(cmd.y, 0, 'f', 1)
                .arg(cmd.c1x, 0, 'f', 1).arg(cmd.c1y, 0, 'f', 1)
                .arg(cmd.c2x, 0, 'f', 1).arg(cmd.c2y, 0, 'f', 1));
            break;
        case PathCommand::Close:
            pathCommands.append("path.closeSubpath()");
            break;
        }
    }
    element->properties.insert("pathCommands", pathCommands);
    return true;
}

const QGradient *QPsdExporterSwiftUIPlugin::drawnGradientOverlay(const QPsdShapeLayerItem *shape)
{
    const QGradient *g = shape->gradient();
    if (!g)
        return nullptr;
    // A diamond overlay arrives as a radial approximation; SwiftUI has no
    // diamond gradient
    if (swiftUIGradientOverlayType(shape) == "Dmnd")
        return nullptr;
    switch (g->type()) {
    case QGradient::LinearGradient:
    case QGradient::RadialGradient:
    case QGradient::ConicalGradient:
        return g;
    default:
        return nullptr;
    }
}

// The fill of a shape layer: a gradient overlay effect replaces it
// (effectiveGradient()); linear, radial and angle gradients and solid
// colours are SwiftUI fills. A diamond gradient, a gradient without a
// SwiftUI form and a pattern fill are left out and reported.
void QPsdExporterSwiftUIPlugin::outputShapeFill(const QPsdShapeLayerItem *shape, const QRectF &rect, Element *element) const
{
    if (const QGradient *overlay = drawnGradientOverlay(shape)) {
        outputGradient(shape, overlay, rect, element);
        return;
    }

    const QBrush brush = shape->brush();
    const QByteArray type = swiftUIFillGradientType(shape);
    const QString kind = swiftUIGradientKindName(type);
    const QString gradientFill = kind.isEmpty() ? u"gradient fill"_s : u"%1 gradient fill"_s.arg(kind);
    if (type == "Dmnd") {
        // QPsdShapeLayerItem gives a radial approximation or a texture
        reportUnsupported(shape, gradientFill);
        return;
    }
    if (const QGradient *g = brush.gradient()) {
        outputGradient(shape, g, rect, element);
        return;
    }
    if (brush.style() == Qt::TexturePattern) {
        reportUnsupported(shape, gradientFill);
        return;
    }
    if (brush.style() == Qt::NoBrush) {
        if (!shape->vscgPatternId().isEmpty())
            reportUnsupported(shape, u"pattern fill"_s);
        else if (!type.isEmpty())
            reportUnsupported(shape, gradientFill); // e.g. a noise gradient
        return;
    }
    element->modifiers.append(u".fill(%1)"_s.arg(colorValue(brush.color())));
}

// The vector stroke of a shape layer in one colour. A gradient or pattern
// stroke, dashes, line caps and joins other than butt and miter, and an
// alignment the shape cannot draw are left out and reported.
void QPsdExporterSwiftUIPlugin::outputShapeStroke(const QPsdShapeLayerItem *shape, Element *element) const
{
    const QPen pen = shape->pen();
    if (pen.style() == Qt::NoPen)
        return;
    if (!shape->strokePatternId().isEmpty()) {
        reportUnsupported(shape, u"pattern stroke"_s);
        return;
    }
    if (pen.brush().gradient()) {
        reportUnsupported(shape, u"gradient stroke"_s);
        return;
    }
    if (pen.brush().style() == Qt::TexturePattern) {
        // The diamond gradient, rendered into a texture
        reportUnsupported(shape, u"diamond gradient stroke"_s);
        return;
    }

    const auto pathType = shape->pathInfo().type;
    if (pen.style() != Qt::SolidLine)
        reportUnsupported(shape, u"stroke dash"_s);
    if (pathType == QPsdAbstractLayerItem::PathInfo::Path) {
        if (pen.capStyle() == Qt::RoundCap)
            reportUnsupported(shape, u"stroke cap Round"_s);
        else if (pen.capStyle() == Qt::SquareCap)
            reportUnsupported(shape, u"stroke cap Square"_s);
    }
    if (pathType != QPsdAbstractLayerItem::PathInfo::RoundedRectangle) {
        if (pen.joinStyle() == Qt::RoundJoin)
            reportUnsupported(shape, u"stroke join Round"_s);
        else if (pen.joinStyle() == Qt::BevelJoin)
            reportUnsupported(shape, u"stroke join Bevel"_s);
    }

    const qreal strokeWidth = computeStrokeWidth(pen, unitScale);
    const QString color = colorValue(pen.color());
    const auto alignment = shape->strokeAlignment();
    if (pathType == QPsdAbstractLayerItem::PathInfo::Path) {
        // A Path has no inset form: the stroke is centred on the outline
        if (alignment == QPsdShapeLayerItem::StrokeInside)
            reportUnsupported(shape, u"stroke alignment Inside"_s);
        else if (alignment == QPsdShapeLayerItem::StrokeOutside)
            reportUnsupported(shape, u"stroke alignment Outside"_s);
        element->modifiers.append(u".stroke(%1, lineWidth: %2)"_s.arg(color).arg(strokeWidth, 0, 'f', 1));
        return;
    }
    switch (alignment) {
    case QPsdShapeLayerItem::StrokeInside:
        // SwiftUI InsettableShape has .strokeBorder which draws inside
        element->modifiers.append(u".strokeBorder(%1, lineWidth: %2)"_s.arg(color).arg(strokeWidth, 0, 'f', 1));
        break;
    case QPsdShapeLayerItem::StrokeOutside:
        // Drawn centred on the outline
        reportUnsupported(shape, u"stroke alignment Outside"_s);
        Q_FALLTHROUGH();
    case QPsdShapeLayerItem::StrokeCenter:
        element->modifiers.append(u".stroke(%1, lineWidth: %2)"_s.arg(color).arg(strokeWidth, 0, 'f', 1));
        break;
    }
}

bool QPsdExporterSwiftUIPlugin::outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports) const
{
    Q_UNUSED(imports);
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    const auto pathInfo = shape->pathInfo();

    QRect rect = shape->rect();
    qreal centerX = (rect.x() + rect.width() / 2.0) * horizontalScale;
    qreal centerY = (rect.y() + rect.height() / 2.0) * verticalScale;

    switch (pathInfo.type) {
    case QPsdAbstractLayerItem::PathInfo::None: {
        element->type = "Rectangle";

        // Fill
        outputShapeFill(shape, rect, element);

        element->modifiers.append(u".frame(width: %1, height: %2)"_s
            .arg(rect.width() * horizontalScale, 0, 'f', 1)
            .arg(rect.height() * verticalScale, 0, 'f', 1));
        element->modifiers.append(u".position(x: %1, y: %2)"_s.arg(centerX, 0, 'f', 1).arg(centerY, 0, 'f', 1));
        break;
    }
    case QPsdAbstractLayerItem::PathInfo::Rectangle: {
        element->type = "Rectangle";

        // Fill
        outputShapeFill(shape, rect, element);

        // Stroke
        outputShapeStroke(shape, element);

        element->modifiers.append(u".frame(width: %1, height: %2)"_s
            .arg(pathInfo.rect.width() * horizontalScale, 0, 'f', 1)
            .arg(pathInfo.rect.height() * verticalScale, 0, 'f', 1));
        element->modifiers.append(u".position(x: %1, y: %2)"_s.arg(centerX, 0, 'f', 1).arg(centerY, 0, 'f', 1));
        break;
    }
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: {
        element->type = "RoundedRectangle";
        element->properties.insert("cornerRadius", pathInfo.radius * unitScale);

        // Fill
        outputShapeFill(shape, rect, element);

        // Stroke
        outputShapeStroke(shape, element);

        element->modifiers.append(u".frame(width: %1, height: %2)"_s
            .arg(pathInfo.rect.width() * horizontalScale, 0, 'f', 1)
            .arg(pathInfo.rect.height() * verticalScale, 0, 'f', 1));
        element->modifiers.append(u".position(x: %1, y: %2)"_s.arg(centerX, 0, 'f', 1).arg(centerY, 0, 'f', 1));
        break;
    }
    case QPsdAbstractLayerItem::PathInfo::Path: {
        element->type = "Path";

        if (!outputPath(pathInfo.path, element))
            return false;

        // Fill
        outputShapeFill(shape, rect, element);

        // Stroke
        outputShapeStroke(shape, element);

        element->modifiers.append(u".position(x: %1, y: %2)"_s.arg(centerX, 0, 'f', 1).arg(centerY, 0, 'f', 1));
        break;
    }
    default:
        break;
    }

    if (!outputBase(shapeIndex, element, imports))
        return false;

    return true;
}

bool QPsdExporterSwiftUIPlugin::outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const
{
    Q_UNUSED(imports);
    const auto *image = dynamic_cast<const QPsdImageLayerItem *>(model()->layerItem(imageIndex));

    // Check if we need to apply fillOpacity to image content
    const qreal fillOpacity = image->fillOpacity();
    const bool hasEffects = !image->dropShadow().isEmpty() || !image->effects().isEmpty() || image->border();
    const bool needsFillOpacity = hasEffects && fillOpacity < 1.0;

    // Policy: the gradient overlay is not painted into the asset
    if (image->hasGradientOverlay())
        reportUnsupported(image, u"gradient overlay effect"_s);

    QString name;
    bool done = false;
    const auto linkedFile = image->linkedFile();
    if (!linkedFile.type.isEmpty()) {
        QImage qimage = image->linkedImage();
        if (!qimage.isNull()) {
            if (imageScaling) {
                qimage = qimage.scaled(image->rect().width() * horizontalScale, image->rect().height() * verticalScale, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            }
            if (needsFillOpacity) {
                applyFillOpacity(qimage, fillOpacity);
            }
            name = sanitizeImageName(QFileInfo(linkedFile.name).baseName(), linkedFile.uniqueId);
            done = saveImageAsset(name, qimage);
        }
    }
    if (!done) {
        QImage qimage = image->image();
        if (imageScaling) {
            qimage = qimage.scaled(image->rect().width() * horizontalScale, image->rect().height() * verticalScale, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        if (needsFillOpacity) {
            applyFillOpacity(qimage, fillOpacity);
        }
        name = sanitizeImageName(image->name());
        saveImageAsset(name, qimage);
    }

    element->type = "Image";
    element->properties.insert("imageName", name);

    QRect rect = image->rect();
    qreal centerX = (rect.x() + rect.width() / 2.0) * horizontalScale;
    qreal centerY = (rect.y() + rect.height() / 2.0) * verticalScale;

    element->modifiers.append(".resizable()");
    element->modifiers.append(".aspectRatio(contentMode: .fit)");
    element->modifiers.append(u".frame(width: %1, height: %2)"_s
        .arg(rect.width() * horizontalScale, 0, 'f', 1)
        .arg(rect.height() * verticalScale, 0, 'f', 1));
    element->modifiers.append(u".position(x: %1, y: %2)"_s.arg(centerX, 0, 'f', 1).arg(centerY, 0, 'f', 1));

    // One solid stroke effect as a border; the others are reported by
    // reportOmissions()
    const auto *border = image->border();
    if (swiftUIDrawsImageBorder(image)) {
        qreal strokeWidth = border->size() * unitScale;
        element->modifiers.append(u".overlay(Rectangle().stroke(%1, lineWidth: %2))"_s
            .arg(colorValue(border->color()))
            .arg(strokeWidth, 0, 'f', 1));
    }

    if (!outputBase(imageIndex, element, imports))
        return false;

    return true;
}

// Reports what the SwiftUI view of the layer at index leaves out: adjustment
// layers (which emit no view), blend modes without a SwiftUI BlendMode and
// every group blend mode (a Group hands its modifiers to each child),
// clipping masks, layer masks, vector masks of non-shape layers, layer
// effects the output functions do not draw, layer blur, the fill opacity of
// a shape or text with effects, and text attributes (reportTextOmissions()).
// The fill and stroke attributes of shapes are reported where they are left
// out (outputShapeFill(), outputShapeStroke(), outputGradient()).
// With drawn false (reportUndrawnContent()) no effect is drawn, and the text
// and vector mask attributes of content that is not there are not reported.
void QPsdExporterSwiftUIPlugin::reportOmissions(const QModelIndex &index, bool drawn) const
{
    const auto *item = model()->layerItem(index);
    if (!item)
        return;
    const auto type = item->type();
    if (type == QPsdAbstractLayerItem::Adjustment) {
        const auto *adjustment = static_cast<const QPsdAdjustmentLayerItem *>(item);
        reportUnsupported(item, u"adjustment layer %1"_s.arg(swiftUIAdjustmentName(adjustment->adjustmentKey())));
        return;
    }

    if (type == QPsdAbstractLayerItem::Folder) {
        const auto mode = swiftUIGroupBlendMode(item);
        if (!swiftUIIsPlainBlend(mode))
            reportUnsupported(item, u"group blend mode %1"_s.arg(swiftUIBlendName(mode)));
    } else {
        const auto mode = item->record().blendMode();
        if (!swiftUIIsPlainBlend(mode) && swiftUIBlendMode(mode).isEmpty())
            reportUnsupported(item, u"blend mode %1"_s.arg(swiftUIBlendName(mode)));
    }

    // A clipped layer needs a base layer below it in the same group
    if (item->record().clipping() == QPsdLayerRecord::NonBase
        && index.row() + 1 < model()->rowCount(index.parent())) {
        reportUnsupported(item, u"clipping mask"_s);
    }

    if (!item->layerMask().isNull())
        reportUnsupported(item, u"layer mask"_s);
    // A shape's vector mask is its geometry
    if (type == QPsdAbstractLayerItem::Shape) {
        if (!drawn) {
            // reportUndrawnContent()
        } else {
            if (item->vectorMaskFeather() > 0)
                reportUnsupported(item, u"vector mask feather"_s);
            if (item->vectorMaskDensity() < 255)
                reportUnsupported(item, u"vector mask density"_s);
        }
    } else if (item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None) {
        reportUnsupported(item, u"vector mask"_s);
    }

    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item);
    for (const SwiftUIEffect effect : swiftUILayerEffects(item)) {
        switch (effect) {
        case SwiftUIEffect::GradientOverlay:
            // Image layers: outputImage() handles their gradient overlay
            if (drawn && type == QPsdAbstractLayerItem::Image)
                continue;
            // Shape layers: drawn as the fill (outputShapeFill())
            if (drawn && shape && drawnGradientOverlay(shape))
                continue;
            break;
        case SwiftUIEffect::Stroke: {
            // outputImage() draws the top-most solid stroke as a border
            const auto borders = item->borders();
            bool skipFirst = drawn && swiftUIDrawsImageBorder(item);
            bool reported = false;
            for (const QPsdBorder *b : borders) {
                if (!b || !b->isEnable())
                    continue;
                if (skipFirst) {
                    skipFirst = false;
                    continue;
                }
                switch (b->fillType()) {
                case QPsdBorder::Gradient: reportUnsupported(item, u"gradient stroke effect"_s); break;
                case QPsdBorder::Pattern: reportUnsupported(item, u"pattern stroke effect"_s); break;
                default: reportUnsupported(item, u"stroke effect"_s); break;
                }
                reported = true;
            }
            if (!reported && borders.isEmpty())
                reportUnsupported(item, u"stroke effect"_s);
            continue; }
        default:
            break;
        }
        reportUnsupported(item, swiftUIEffectName(effect));
    }
    if (item->layerBlur() > 0)
        reportUnsupported(item, u"layer blur"_s);

    // With effects, outputBase() uses the layer opacity only; image layers
    // apply the fill opacity to their pixels (outputImage())
    if ((!drawn || type == QPsdAbstractLayerItem::Shape || type == QPsdAbstractLayerItem::Text)
        && computeEffectiveOpacity(item).hasEffects && item->fillOpacity() < 1.0) {
        reportUnsupported(item, u"fill opacity"_s);
    }

    if (drawn && type == QPsdAbstractLayerItem::Text)
        reportTextOmissions(static_cast<const QPsdTextLayerItem *>(item));
}

// The content of a visible layer that gets no view: a Native hint emits only
// an empty Group or Button, and the view file of a text, shape or image
// Component is empty
void QPsdExporterSwiftUIPlugin::reportUndrawnContent(const QModelIndex &index) const
{
    const auto *item = model()->layerItem(index);
    if (!model()->layerHint(index).visible || !item->isVisible())
        return;
    switch (item->type()) {
    case QPsdAbstractLayerItem::Text:
        reportUnsupported(item, u"text"_s);
        break;
    case QPsdAbstractLayerItem::Image:
        reportUnsupported(item, u"layer image"_s);
        break;
    case QPsdAbstractLayerItem::Shape: {
        const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
        const QByteArray gradientType = swiftUIFillGradientType(shape);
        const QString kind = swiftUIGradientKindName(gradientType);
        const QBrush brush = shape->brush();
        if (!gradientType.isEmpty() || brush.gradient() || brush.style() == Qt::TexturePattern) {
            reportUnsupported(item, kind.isEmpty() ? u"gradient fill"_s : u"%1 gradient fill"_s.arg(kind));
        } else if (!shape->vscgPatternId().isEmpty()) {
            reportUnsupported(item, u"pattern fill"_s);
        } else if (brush.style() != Qt::NoBrush) {
            reportUnsupported(item, u"fill"_s);
        }
        const QPen pen = shape->pen();
        if (pen.style() != Qt::NoPen) {
            reportUnsupported(item, !shape->strokePatternId().isEmpty() ? u"pattern stroke"_s
                                  : pen.brush().gradient() ? u"gradient stroke"_s
                                  : pen.brush().style() == Qt::TexturePattern ? u"diamond gradient stroke"_s
                                                                              : u"stroke"_s);
        }
        // The outline of a rounded rectangle or a path
        const auto path = shape->pathInfo().type;
        if (path == QPsdAbstractLayerItem::PathInfo::RoundedRectangle
            || path == QPsdAbstractLayerItem::PathInfo::Path) {
            reportUnsupported(item, u"vector mask"_s);
        }
        break; }
    case QPsdAbstractLayerItem::Folder: {
        const auto *folder = static_cast<const QPsdFolderLayerItem *>(item);
        if (folder->artboardRect().isValid() && folder->artboardBackground() != Qt::transparent)
            reportUnsupported(item, u"fill"_s);
        reportUndrawnChildren(index);
        break; }
    default:
        break;
    }
}

// The layers of a group with the Native hint are not emitted, except those a
// button takes as its source. A group holding such a source is searched; any
// other group stands for its layers
void QPsdExporterSwiftUIPlugin::reportUndrawnChildren(const QModelIndex &index) const
{
    const std::function<bool(const QModelIndex &)> holdsSource = [&](const QModelIndex &parent) {
        for (int i = 0; i < model()->rowCount(parent); ++i) {
            const QModelIndex child = model()->index(i, 0, parent);
            if (isMergedSource(child) || holdsSource(child))
                return true;
        }
        return false;
    };
    for (int i = model()->rowCount(index) - 1; i >= 0; i--) {
        const QModelIndex child = model()->index(i, 0, index);
        const QPsdAbstractLayerItem *item = model()->layerItem(child);
        const auto hint = model()->layerHint(child);
        if (isMergedSource(child) || hint.type == QPsdExporterTreeItemModel::ExportHint::Skip
            || !hint.visible || !item->isVisible()) {
            continue;
        }
        if (holdsSource(child))
            reportUndrawnChildren(child);
        else if (hint.type == QPsdExporterTreeItemModel::ExportHint::Merged)
            reportUnsupported(item, u"merged export hint"_s);
        else
            reportUnsupported(item, u"layer"_s);
    }
}

// Text attributes outputText() does not emit
void QPsdExporterSwiftUIPlugin::reportTextOmissions(const QPsdTextLayerItem *text) const
{
    if (text->isWarped())
        reportUnsupported(text, u"text warp"_s);
    if (!text->textPath().isEmpty())
        reportUnsupported(text, u"text on path"_s);
    if (text->orientation() == Qt::Vertical)
        reportUnsupported(text, u"vertical text"_s);
    {
        const QTransform t = text->transform();
        if (qAbs(text->rotationAngle()) > 0.01)
            reportUnsupported(text, u"text transform rotation"_s);
        else if (qAbs(t.m11() - 1.0) > 0.001 || qAbs(t.m22() - 1.0) > 0.001
                 || qAbs(t.m12()) > 0.001 || qAbs(t.m21()) > 0.001)
            reportUnsupported(text, u"text transform"_s);
    }
    const auto aa = text->antiAliasMethod();
    if (aa == QPsdTextLayerItem::AntiAliasMethod::None)
        reportUnsupported(text, u"anti-aliasing None"_s);
    else if (aa == QPsdTextLayerItem::AntiAliasMethod::Strong)
        reportUnsupported(text, u"anti-aliasing Strong"_s);

    const auto runs = text->runs();
    QString fullText;
    for (const auto &run : runs)
        fullText += run.text;
    const bool multiLine = fullText.trimmed().contains(u'\n');
    for (const auto &run : runs) {
        if (qAbs(run.horizontalScale - 1.0) > 0.001 || qAbs(run.verticalScale - 1.0) > 0.001)
            reportUnsupported(text, u"glyph scale"_s);
        if (qAbs(run.baselineShift) > 0.001)
            reportUnsupported(text, u"baseline shift"_s);
        if (multiLine && run.lineHeight > 0)
            reportUnsupported(text, u"leading"_s);
        if (!run.listMarker.isEmpty())
            reportUnsupported(text, u"list marker"_s);
        const auto hAlign = run.alignment & Qt::AlignHorizontal_Mask;
        if (hAlign == Qt::AlignJustify)
            reportUnsupported(text, u"text justification"_s);
        // Several runs are laid out in a leading-aligned VStack
        else if (runs.size() > 1 && hAlign != Qt::AlignLeft && hAlign != 0)
            reportUnsupported(text, u"text alignment"_s);
    }
}

bool QPsdExporterSwiftUIPlugin::traverseTree(const QModelIndex &index, Element *parent, ImportData *imports, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload) const
{
    const QPsdAbstractLayerItem *item = model()->layerItem(index);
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

    // What SwiftUI cannot express of the layer is left out of its view and
    // reported, never rasterized
    if (item && type != QPsdExporterTreeItemModel::ExportHint::Merged
        && type != QPsdExporterTreeItemModel::ExportHint::Skip) {
        const bool drawn = type != QPsdExporterTreeItemModel::ExportHint::Native
            && (type != QPsdExporterTreeItemModel::ExportHint::Component
                || item->type() == QPsdAbstractLayerItem::Folder);
        reportOmissions(index, drawn);
        if (!drawn)
            reportUndrawnContent(index);
    }

    switch (type) {
    case QPsdExporterTreeItemModel::ExportHint::Embed: {
        Element element;
        element.id = id;

        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder:
            outputFolder(index, &element, imports, exports);
            break;
        case QPsdAbstractLayerItem::Text:
            outputText(index, &element, imports);
            break;
        case QPsdAbstractLayerItem::Shape:
            outputShape(index, &element, imports);
            break;
        case QPsdAbstractLayerItem::Image:
            outputImage(index, &element, imports);
            break;
        default:
            break;
        }

        // An adjustment layer has no view (reportOmissions()); modifiers
        // without a view would not be Swift
        if (element.type.isEmpty())
            break;

        if (!hint.visible) {
            element.modifiers.append(".hidden()");
        }

        if (!id.isEmpty()) {
            exports->insert(id);
        }

        parent->children.append(element);
        break;
    }
    case QPsdExporterTreeItemModel::ExportHint::Native: {
        Element element;
        element.id = id;

        switch (hint.baseElement) {
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::TouchArea:
        // TODO: map QtQuickControls types to native SwiftUI equivalents
        // (Toggle / Picker / Stepper / Slider / TabView / etc.).
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::CheckBox:
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::ComboBox:
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::RadioButton:
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Slider:
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::SpinBox:
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Switch:
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::TabBar:
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::TabButton:
            element.type = "Group";
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted:
            element.type = "Button";
            break;
        }

        if (!outputBase(index, &element, imports))
            return false;

        if (element.type == "Button"_L1) {
            // The layers named by textSource/imageSource are the button's
            // label. They are laid out relative to the button's own frame.
            const QRect buttonRect = item->rect();
            element.modifiers.prepend(u".position(x: %1, y: %2)"_s
                .arg((buttonRect.x() + buttonRect.width() / 2.0) * horizontalScale, 0, 'f', 1)
                .arg((buttonRect.y() + buttonRect.height() / 2.0) * verticalScale, 0, 'f', 1));
            element.modifiers.prepend(u".frame(width: %1, height: %2)"_s
                .arg(buttonRect.width() * horizontalScale, 0, 'f', 1)
                .arg(buttonRect.height() * verticalScale, 0, 'f', 1));
            Element label;
            label.type = "ZStack";
            const auto mergedLayers = indexMergeMap.values(index);
            for (const auto &mergedIndex : mergedLayers) {
                const auto *source = model()->layerItem(mergedIndex);
                Element child;
                switch (source->type()) {
                case QPsdAbstractLayerItem::Text:
                    outputText(mergedIndex, &child, imports);
                    break;
                case QPsdAbstractLayerItem::Image:
                    outputImage(mergedIndex, &child, imports);
                    break;
                case QPsdAbstractLayerItem::Shape:
                    outputShape(mergedIndex, &child, imports);
                    break;
                default:
                    // A folder or adjustment layer cannot be a button label
                    if (model()->layerHint(mergedIndex).visible && source->isVisible())
                        reportUnsupported(source, u"button label"_s);
                    continue;
                }
                if (child.type.isEmpty())
                    continue;
                // The source is drawn here, not by traverseTree()
                if (!reportedSources.contains(mergedIndex)) {
                    reportedSources.insert(mergedIndex);
                    reportOmissions(mergedIndex);
                }
                // outputX positions in canvas coordinates; make it relative to the button
                static const QRegularExpression positionRe(uR"(^\.position\(x: (-?[0-9.]+), y: (-?[0-9.]+)\)$)"_s);
                for (auto &modifier : child.modifiers) {
                    const auto m = positionRe.match(modifier);
                    if (m.hasMatch()) {
                        modifier = u".position(x: %1, y: %2)"_s
                            .arg(m.captured(1).toDouble() - buttonRect.x() * horizontalScale, 0, 'f', 1)
                            .arg(m.captured(2).toDouble() - buttonRect.y() * verticalScale, 0, 'f', 1);
                    }
                }
                label.children.append(child);
            }
            if (!label.children.isEmpty())
                element.children.append(label);
        }

        if (!hint.visible) {
            element.modifiers.append(".hidden()");
        }

        if (!id.isEmpty()) {
            exports->insert(id);
        }

        parent->children.append(element);
        break;
    }
    case QPsdExporterTreeItemModel::ExportHint::Component: {
        ImportData i;
        ExportData x;

        Element component;

        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder:
            outputFolder(index, &component, &i, &x);
            break;
        case QPsdAbstractLayerItem::Image:
            outputImage(index, &component, &i);
            break;
        // A text or shape layer has no children for saveTo() to write
        // (reportUndrawnContent())
        default:
            break;
        }

        saveTo(hint.componentName, &component, i, x);

        Element element;
        element.type = hint.componentName;
        element.id = id;

        if (!outputBase(index, &element, imports))
            return false;

        if (!hint.visible) {
            element.modifiers.append(".hidden()");
        }

        if (!id.isEmpty()) {
            exports->insert(id);
        }

        parent->children.append(element);
        break;
    }
    case QPsdExporterTreeItemModel::ExportHint::Merged:
        // Only a Button's textSource/imageSource (handled above) takes a
        // layer's content; otherwise the layer produces no view
        if (item && hint.visible && item->isVisible())
            reportUnsupported(item, u"merged export hint"_s);
        return true;
    case QPsdExporterTreeItemModel::ExportHint::Skip:
        return true;
    }

    return true;
}

bool QPsdExporterSwiftUIPlugin::traverseElement(QTextStream &out, const Element *element, int level) const
{
    out << indentString(level);

    // Handle special element types
    if (element->type == "Text") {
        QString content = element->properties.value("content").toString();
        out << "Text(\"" << content << "\")";
    } else if (element->type == "Image") {
        QString imageName = element->properties.value("imageName").toString();
        out << "Image(\"" << imageName << "\")";
    } else if (element->type == "RoundedRectangle") {
        qreal cornerRadius = element->properties.value("cornerRadius").toDouble();
        out << "RoundedRectangle(cornerRadius: " << QString::number(cornerRadius, 'f', 1) << ")";
    } else if (element->type == "Path") {
        out << "Path { path in\n";
        level++;
        QStringList pathCommands = element->properties.value("pathCommands").toStringList();
        for (const QString &cmd : pathCommands) {
            out << indentString(level) << cmd << "\n";
        }
        level--;
        out << indentString(level) << "}";
    } else if (element->type == "Button") {
        out << "Button(action: {}) {\n";
        if (element->children.isEmpty()) {
            out << indentString(level + 1) << "EmptyView()\n";
        } else {
            for (const auto &child : element->children) {
                traverseElement(out, &child, level + 1);
                out << "\n";
            }
        }
        out << indentString(level) << "}";
    } else if (element->type == "ZStack" || element->type == "VStack" || element->type == "HStack" || element->type == "Group") {
        QString alignment = element->properties.value("alignment").toString();
        QString spacing = element->properties.value("spacing").toString();

        out << element->type;
        if (!alignment.isEmpty() || !spacing.isEmpty()) {
            out << "(";
            bool first = true;
            if (!alignment.isEmpty()) {
                out << "alignment: " << alignment;
                first = false;
            }
            if (!spacing.isEmpty()) {
                if (!first) out << ", ";
                out << "spacing: " << spacing;
            }
            out << ")";
        }

        out << " {\n";
        level++;
        for (const auto &child : element->children) {
            traverseElement(out, &child, level);
            out << "\n";
        }
        level--;
        out << indentString(level) << "}";
    } else {
        // Default handling
        out << element->type;
        if (!element->children.isEmpty()) {
            out << " {\n";
            level++;
            for (const auto &child : element->children) {
                traverseElement(out, &child, level);
                out << "\n";
            }
            level--;
            out << indentString(level) << "}";
        }
    }

    // Output modifiers
    for (const QString &modifier : element->modifiers) {
        out << "\n" << indentString(level + 1) << modifier;
    }

    return true;
}

bool QPsdExporterSwiftUIPlugin::saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const
{
    Q_UNUSED(exports);

    QString viewsPath = dir.absoluteFilePath("Views");
    QDir viewsDir(viewsPath);
    if (!viewsDir.exists()) {
        viewsDir.mkpath(".");
    }

    QFile file(viewsDir.absoluteFilePath(baseName + ".swift"));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QTextStream out(&file);

    // License text
    writeLicenseHeader(out);

    // Imports
    out << "import SwiftUI\n";
    auto importList = imports.values();
    std::sort(importList.begin(), importList.end());
    for (const auto &import : importList) {
        if (import != "SwiftUI") {
            out << "import " << import << "\n";
        }
    }
    out << "\n";

    // Struct definition
    out << "struct " << baseName << ": View {\n";
    out << indentString(1) << "var body: some View {\n";

    // Wrap content in ZStack
    out << indentString(2) << "ZStack {\n";

    for (const auto &child : element->children) {
        traverseElement(out, &child, 3);
        out << "\n";
    }

    out << indentString(2) << "}\n";

    // Add frame for root size
    qreal width = element->properties.value("width").toDouble();
    qreal height = element->properties.value("height").toDouble();
    if (width > 0 && height > 0) {
        out << indentString(2) << ".frame(width: " << QString::number(width, 'f', 1)
            << ", height: " << QString::number(height, 'f', 1) << ")\n";
    }

    out << indentString(1) << "}\n";
    out << "}\n";

    // Preview
    out << "\n";
    out << "#Preview {\n";
    out << indentString(1) << baseName << "()\n";
    out << "}\n";

    return true;
}

bool QPsdExporterSwiftUIPlugin::exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const
{
    if (!initializeExport(model, to, config)) {
        return false;
    }

    // Create Assets.xcassets/Images directory
    QString assetsPath = dir.absoluteFilePath("Assets.xcassets/Images");
    assetsDir = QDir(assetsPath);
    if (!assetsDir.exists()) {
        assetsDir.mkpath(".");
    }

    // Create Assets.xcassets/Contents.json
    QFile assetsContents(dir.absoluteFilePath("Assets.xcassets/Contents.json"));
    if (assetsContents.open(QIODevice::WriteOnly)) {
        QJsonObject contents;
        QJsonObject info;
        info["author"] = "xcode";
        info["version"] = 1;
        contents["info"] = info;
        assetsContents.write(QJsonDocument(contents).toJson());
        assetsContents.close();
    }

    // Create Images/Contents.json
    QFile imagesContents(assetsDir.absoluteFilePath("Contents.json"));
    if (imagesContents.open(QIODevice::WriteOnly)) {
        QJsonObject contents;
        QJsonObject info;
        info["author"] = "xcode";
        info["version"] = 1;
        contents["info"] = info;
        QJsonObject properties;
        properties["provides-namespace"] = true;
        contents["properties"] = properties;
        imagesContents.write(QJsonDocument(contents).toJson());
        imagesContents.close();
    }

    reportedSources.clear();

    ImportData imports;
    imports.insert("SwiftUI");
    ExportData exports;

    Element rootElement;
    rootElement.type = "ZStack";
    rootElement.properties.insert("width", canvasSize().width() * horizontalScale);
    rootElement.properties.insert("height", canvasSize().height() * verticalScale);

    for (int i = model->rowCount(QModelIndex {}) - 1; i >= 0; i--) {
        QModelIndex childIndex = model->index(i, 0, QModelIndex {});
        if (!traverseTree(childIndex, &rootElement, &imports, &exports, std::nullopt))
            return false;
    }

    // Flattened PSD: with no layers, the merged image is the asset shown.
    // With layers it never stands in for the screen, even when they all
    // produce nothing (docs/export_policy.md)
    if (model->rowCount(QModelIndex {}) == 0) {
        const QImage merged = model->guiLayerTreeItemModel()->mergedImage();
        if (!merged.isNull()) {
            const QString name = sanitizeImageName(u"merged"_s);
            if (saveImageAsset(name, merged)) {
                Element img;
                img.type = "Image";
                img.properties.insert("imageName", name);
                const qreal w = canvasSize().width() * horizontalScale;
                const qreal h = canvasSize().height() * verticalScale;
                img.modifiers.append(".resizable()");
                img.modifiers.append(".aspectRatio(contentMode: .fit)");
                img.modifiers.append(u".frame(width: %1, height: %2)"_s.arg(w, 0, 'f', 1).arg(h, 0, 'f', 1));
                img.modifiers.append(u".position(x: %1, y: %2)"_s.arg(w / 2, 0, 'f', 1).arg(h / 2, 0, 'f', 1));
                rootElement.children.append(img);
            }
        }
    }

    return saveTo("MainView", &rootElement, imports, exports);
}

QT_END_NAMESPACE

#include "swiftui.moc"
