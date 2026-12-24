// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>

#include <QtCore/QBuffer>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QtMath>

#include <QtGui/QImage>

#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdCore/qpsdbevleffect.h>
#include <QtPsdCore/qpsddescriptor.h>
#include <QtPsdCore/qpsdenum.h>
#include <QtPsdCore/qpsdiglweffect.h>
#include <QtPsdCore/qpsdoglweffect.h>
#include <QtPsdCore/qpsdshadoweffect.h>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/qpsdvectorstrokecontentsetting.h>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

QT_BEGIN_NAMESPACE

class QPsdExporterFigmaPlugin : public QPsdExporterPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdExporterFactoryInterface" FILE "figma.json")
public:
    int priority() const override { return 900; }
    QIcon icon() const override {
        return QIcon(":/figma/figma.png");
    }
    QString name() const override {
        return tr("&Figma");
    }
    ExportType exportType() const override { return QPsdExporterPlugin::File; }
    QHash<QString, QString> filters() const override {
        return {{ tr("Figma JSON (*.figma.json)"), ".figma.json" }};
    }
    bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const override;

private:
    // Blend mode string conversion
    static QString blendModeToFigma(const QPsdAbstractLayerItem *item);

    // Color helpers
    static QJsonObject colorToJson(const QColor &color);
    static QJsonArray solidFill(const QColor &color, qreal opacity = 1.0);
    static QJsonArray brushToFills(const QBrush &brush, const QRectF &bounds, qreal opacity = 1.0);
    static QJsonArray gradientToFills(const QGradient *gradient, const QRectF &bounds, qreal opacity = 1.0);

    // SVG path from PathCommand list
    static QString commandsToSvgPath(const QList<PathCommand> &commands);

    // Effects
    static QJsonArray buildEffects(const QPsdAbstractLayerItem *item);

    // Bounding box
    static QJsonObject boundingBox(const QRect &rect);

    // Image to base64 PNG
    static QString imageToBase64(const QImage &image);

    // Node builders
    QJsonObject buildTextNode(const QPsdTextLayerItem *text, const QModelIndex &index) const;
    QJsonObject buildShapeNode(const QPsdShapeLayerItem *shape, const QModelIndex &index) const;
    QJsonObject buildImageNode(const QPsdImageLayerItem *image, const QModelIndex &index) const;
    QJsonObject buildFolderNode(const QPsdFolderLayerItem *folder, const QModelIndex &index,
                                const QPsdExporterTreeItemModel *model, QJsonObject &images) const;

    // Recursive tree traversal
    QJsonObject buildNode(const QModelIndex &index, const QPsdExporterTreeItemModel *model,
                          QJsonObject &images) const;

    // Report what the Figma JSON leaves out of the layer at index (blend
    // mode, effects, masks, clipping, fill opacity, text features). Fills
    // and strokes are reported by buildShapeNode() where they are dropped.
    void reportOmissions(const QModelIndex &index, const QPsdExporterTreeItemModel *model) const;
};

// ─── Helpers ──────────────────────────────────────────────────────────────

namespace {

// The blend mode of a group: Photoshop stores it in the section divider
// (lsdk, else lsct), and the layer record of a pass-through group may still
// say Normal, so the record is only the last resort.
QPsdBlend::Mode groupBlendMode(const QPsdAbstractLayerItem *item)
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

// The blend mode a layer composites with; for a group the divider's
QPsdBlend::Mode effectiveBlendMode(const QPsdAbstractLayerItem *item)
{
    return item->type() == QPsdAbstractLayerItem::Folder ? groupBlendMode(item) : item->record().blendMode();
}

// The Figma BlendMode of a Photoshop blend mode, empty when Figma has none
QString figmaBlendMode(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::PassThrough: return u"PASS_THROUGH"_s;
    case QPsdBlend::Invalid:
    case QPsdBlend::Normal: return u"NORMAL"_s;
    case QPsdBlend::Darken: return u"DARKEN"_s;
    case QPsdBlend::Multiply: return u"MULTIPLY"_s;
    case QPsdBlend::LinearBurn: return u"LINEAR_BURN"_s;
    case QPsdBlend::ColorBurn: return u"COLOR_BURN"_s;
    case QPsdBlend::Lighten: return u"LIGHTEN"_s;
    case QPsdBlend::Screen: return u"SCREEN"_s;
    case QPsdBlend::LinearDodge: return u"LINEAR_DODGE"_s;
    case QPsdBlend::ColorDodge: return u"COLOR_DODGE"_s;
    case QPsdBlend::Overlay: return u"OVERLAY"_s;
    case QPsdBlend::SoftLight: return u"SOFT_LIGHT"_s;
    case QPsdBlend::HardLight: return u"HARD_LIGHT"_s;
    case QPsdBlend::Difference: return u"DIFFERENCE"_s;
    case QPsdBlend::Exclusion: return u"EXCLUSION"_s;
    case QPsdBlend::Hue: return u"HUE"_s;
    case QPsdBlend::Saturation: return u"SATURATION"_s;
    case QPsdBlend::Color: return u"COLOR"_s;
    case QPsdBlend::Luminosity: return u"LUMINOSITY"_s;
    // Dissolve, Darker Color, Lighter Color, Vivid Light, Linear Light,
    // Pin Light, Hard Mix, Subtract and Divide have no Figma blend mode
    default: return {};
    }
}

// "Multiply", "Overlay", ... (the names of the shared unsupported report)
QString blendModeName(QPsdBlend::Mode mode)
{
    static const char *const names[] = {
        "Invalid", "PassThrough", "Normal", "Dissolve", "Darken", "Multiply", "ColorBurn",
        "LinearBurn", "DarkerColor", "Lighten", "Screen", "ColorDodge", "LinearDodge",
        "LighterColor", "Overlay", "SoftLight", "HardLight", "VividLight", "LinearLight",
        "PinLight", "HardMix", "Difference", "Exclusion", "Subtract", "Divide", "Hue",
        "Saturation", "Color", "Luminosity",
    };
    static_assert(std::size(names) == QPsdBlend::Luminosity + 1);
    if (mode >= 0 && mode < int(std::size(names)))
        return QString::fromLatin1(names[mode]);
    return QString::fromLatin1(QPsdBlend::toKey(mode)).trimmed();
}

// The Photoshop name of an adjustment layer's kind from its key ("Curves"),
// empty for an unknown key
QString adjustmentKindName(const QByteArray &key)
{
    static const std::pair<const char *, const char *> names[] = {
        { "brit", "Brightness/Contrast" }, { "levl", "Levels" }, { "curv", "Curves" },
        { "expA", "Exposure" }, { "vibA", "Vibrance" }, { "hue2", "Hue/Saturation" },
        { "blnc", "Color Balance" }, { "blwh", "Black & White" }, { "phfl", "Photo Filter" },
        { "mixr", "Channel Mixer" }, { "clrL", "Color Lookup" }, { "nvrt", "Invert" },
        { "post", "Posterize" }, { "thrs", "Threshold" }, { "grdm", "Gradient Map" },
        { "selc", "Selective Color" }, { "grnA", "Grain" },
    };
    for (const auto &[k, name] : names) {
        if (key == k)
            return QString::fromLatin1(name);
    }
    return {};
}

// True when the layer and all its ancestors are shown by the export
bool isShown(const QPsdExporterTreeItemModel *model, const QModelIndex &index)
{
    for (QModelIndex i = index; i.isValid(); i = i.parent()) {
        const auto hint = model->layerHint(i);
        const auto *layer = model->layerItem(i);
        if (hint.type == QPsdExporterTreeItemModel::ExportHint::Skip || !hint.visible || !layer || !layer->isVisible())
            return false;
    }
    return true;
}

// A layer effect kind, as Photoshop names it in the Layer Style dialog
enum LayerEffect {
    DropShadow,
    InnerShadow,
    OuterGlow,
    InnerGlow,
    BevelEmboss,
    Satin,
    ColorOverlay,
    GradientOverlay,
    PatternOverlay,
    Stroke,
    LayerEffectCount
};

// The attribute names of the effect kinds, in report order
constexpr const char *layerEffectNames[LayerEffectCount] = {
    "drop shadow effect",
    "inner shadow effect",
    "outer glow effect",
    "inner glow effect",
    "bevel and emboss effect",
    "satin effect",
    "color overlay effect",
    "gradient overlay effect",
    "pattern overlay effect",
    "stroke effect",
};

struct LayerEffects {
    int count[LayerEffectCount] = {};
    // The Type of the (first) enabled gradient overlay ("Dmnd", "Lnr ", ...)
    QByteArray gradientOverlayType;
};

// The layer's enabled effects with their number of instances: lmfx (every
// instance) before lfx2, the legacy lrFX only without either; nothing when
// masterFXSwitch hides them
LayerEffects enabledLayerEffects(const QPsdAbstractLayerItem *item)
{
    LayerEffects ret;
    const auto info = item->record().additionalLayerInformation();
    const QByteArray key = info.contains("lmfx") ? QByteArray("lmfx")
        : info.contains("lfx2")                  ? QByteArray("lfx2")
                                                 : QByteArray();
    if (!key.isEmpty()) {
        const QVariant v = info.value(key);
        if (!v.canConvert<QPsdDescriptor>())
            return ret;
        const auto fx = v.value<QPsdDescriptor>().data();
        if (!fx.value("masterFXSwitch", true).toBool())
            return ret;
        if (key == "lmfx" && info.contains("lfx2")) {
            const QVariant l = info.value("lfx2");
            if (l.canConvert<QPsdDescriptor>()
                && !l.value<QPsdDescriptor>().data().value("masterFXSwitch", true).toBool())
                return ret;
        }
        struct Kind {
            const char *single;
            const char *multi;
            LayerEffect effect;
            bool enabledByDefault;
        };
        static const Kind kinds[] = {
            { "DrSh", "dropShadowMulti", DropShadow, true },
            { "IrSh", "innerShadowMulti", InnerShadow, false },
            { "OrGl", nullptr, OuterGlow, false },
            { "IrGl", nullptr, InnerGlow, false },
            { "ebbl", nullptr, BevelEmboss, false },
            { "ChFX", nullptr, Satin, false },
            { "SoFi", "solidFillMulti", ColorOverlay, false },
            { "GrFl", "gradientFillMulti", GradientOverlay, false },
            { "patternFill", nullptr, PatternOverlay, false },
            { "FrFX", "frameFXMulti", Stroke, false },
        };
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
                if (!data.value("enab", kind.enabledByDefault).toBool())
                    continue;
                ++ret.count[kind.effect];
                if (kind.effect == GradientOverlay && ret.gradientOverlayType.isEmpty())
                    ret.gradientOverlayType = data.value("Type").value<QPsdEnum>().value();
            }
        }
        return ret;
    }

    for (const QVariant &v : item->effects()) {
        if (v.metaType() == QMetaType::fromType<QPsdShadowEffect>()) {
            const auto e = v.value<QPsdShadowEffect>();
            if (e.isEnabled())
                ++ret.count[e.type() == QPsdAbstractEffect::InnerShadow ? InnerShadow : DropShadow];
        } else if (v.metaType() == QMetaType::fromType<QPsdIglwEffect>()) {
            if (v.value<QPsdIglwEffect>().isEnabled())
                ++ret.count[InnerGlow];
        } else if (v.metaType() == QMetaType::fromType<QPsdOglwEffect>()) {
            if (v.value<QPsdOglwEffect>().isEnabled())
                ++ret.count[OuterGlow];
        } else if (v.metaType() == QMetaType::fromType<QPsdBevlEffect>()) {
            if (v.value<QPsdBevlEffect>().isEnabled())
                ++ret.count[BevelEmboss];
        } else if (v.metaType() == QMetaType::fromType<QPsdSofiEffect>()) {
            if (v.value<QPsdSofiEffect>().isEnabled())
                ++ret.count[ColorOverlay];
        }
    }
    return ret;
}

// The Type of the gradient fill layer (GdFl) or vector stroke content
// (vscg) gradient: "Dmnd" for a diamond gradient
bool isDiamondGradientFill(const QPsdAbstractLayerItem *item)
{
    const auto info = item->record().additionalLayerInformation();
    if (info.contains("GdFl")) {
        const auto gdfl = info.value("GdFl").value<QPsdDescriptor>().data();
        if (gdfl.value("Type").value<QPsdEnum>().value() == "Dmnd")
            return true;
    }
    if (info.contains("vscg")) {
        const auto vscg = info.value("vscg").value<QPsdVectorStrokeContentSetting>();
        if (vscg.type() == QPsdVectorStrokeContentSetting::GradientFill
            && vscg.gradientType() == QPsdVectorStrokeContentSetting::Diamond)
            return true;
    }
    return false;
}

// Text features the Figma TEXT node of this exporter does not carry
QStringList figmaTextOmissions(const QPsdTextLayerItem *text)
{
    QStringList ret;
    if (text->isWarped())
        ret << u"text warp"_s;
    if (text->orientation() == Qt::Vertical)
        ret << u"vertical text"_s;
    if (!text->textPath().isEmpty())
        ret << u"text on path"_s;
    const QTransform t = text->transform();
    if (qAbs(t.m12()) > 0.001 || qAbs(t.m21()) > 0.001
        || qAbs(t.m11() - 1.0) > 0.001 || qAbs(t.m22() - 1.0) > 0.001)
        ret << u"text transform"_s;
    const auto runs = text->runs();
    bool fauxBold = false, fauxItalic = false, scaled = false, shifted = false, list = false;
    bool allCaps = false, smallCaps = false;
    for (const auto &run : runs) {
        fauxBold = fauxBold || run.fauxBold;
        fauxItalic = fauxItalic || run.fauxItalic;
        scaled = scaled || qAbs(run.horizontalScale - 1.0) > 0.001 || qAbs(run.verticalScale - 1.0) > 0.001;
        shifted = shifted || qAbs(run.baselineShift) > 0.001;
        list = list || run.listLevel >= 0;
        allCaps = allCaps || run.fontCaps == 2;
        smallCaps = smallCaps || run.fontCaps == 1;
    }
    if (fauxBold)
        ret << u"faux bold"_s;
    if (fauxItalic)
        ret << u"faux italic"_s;
    if (scaled)
        ret << u"glyph scale"_s;
    if (shifted)
        ret << u"baseline shift"_s;
    if (allCaps)
        ret << u"all caps"_s;
    if (smallCaps)
        ret << u"small caps"_s;
    if (list)
        ret << u"list marker"_s;
    return ret;
}

} // namespace

QString QPsdExporterFigmaPlugin::blendModeToFigma(const QPsdAbstractLayerItem *item)
{
    // A blend mode Figma has no equivalent for is drawn Normal (and
    // reported by reportOmissions())
    const QString mode = figmaBlendMode(effectiveBlendMode(item));
    return mode.isEmpty() ? u"NORMAL"_s : mode;
}

QJsonObject QPsdExporterFigmaPlugin::colorToJson(const QColor &color)
{
    return QJsonObject {
        {"r"_L1, color.redF()},
        {"g"_L1, color.greenF()},
        {"b"_L1, color.blueF()},
        {"a"_L1, color.alphaF()},
    };
}

QJsonArray QPsdExporterFigmaPlugin::solidFill(const QColor &color, qreal opacity)
{
    QColor c = color;
    const qreal alpha = c.alphaF();
    c.setAlphaF(1.0);
    return QJsonArray {
        QJsonObject {
            {"type"_L1, "SOLID"_L1},
            {"color"_L1, colorToJson(c)},
            {"opacity"_L1, alpha * opacity},
            {"visible"_L1, true},
        }
    };
}

QJsonArray QPsdExporterFigmaPlugin::brushToFills(const QBrush &brush, const QRectF &bounds, qreal opacity)
{
    if (brush.style() == Qt::NoBrush)
        return {};

    if (brush.gradient())
        return gradientToFills(brush.gradient(), bounds, opacity);

    return solidFill(brush.color(), opacity);
}

QJsonArray QPsdExporterFigmaPlugin::gradientToFills(const QGradient *gradient, const QRectF &bounds, qreal opacity)
{
    if (!gradient)
        return {};

    QJsonObject fill;
    fill["visible"_L1] = true;
    fill["opacity"_L1] = opacity;

    QJsonArray gradientStops;
    for (const auto &stop : gradient->stops()) {
        QJsonObject s;
        s["position"_L1] = stop.first;
        s["color"_L1] = colorToJson(stop.second);
        gradientStops.append(s);
    }
    fill["gradientStops"_L1] = gradientStops;

    const qreal w = bounds.width();
    const qreal h = bounds.height();

    if (gradient->type() == QGradient::LinearGradient) {
        const auto *lg = static_cast<const QLinearGradient *>(gradient);
        fill["type"_L1] = "GRADIENT_LINEAR"_L1;

        QJsonArray handles;
        handles.append(QJsonObject {
            {"x"_L1, w > 0 ? lg->start().x() / w : 0.0},
            {"y"_L1, h > 0 ? lg->start().y() / h : 0.0},
        });
        handles.append(QJsonObject {
            {"x"_L1, w > 0 ? lg->finalStop().x() / w : 1.0},
            {"y"_L1, h > 0 ? lg->finalStop().y() / h : 1.0},
        });
        // Third handle: perpendicular point (for the gradient width)
        const qreal dx = lg->finalStop().x() - lg->start().x();
        const qreal dy = lg->finalStop().y() - lg->start().y();
        handles.append(QJsonObject {
            {"x"_L1, w > 0 ? (lg->start().x() - dy) / w : 0.0},
            {"y"_L1, h > 0 ? (lg->start().y() + dx) / h : 1.0},
        });
        fill["gradientHandlePositions"_L1] = handles;
    } else if (gradient->type() == QGradient::RadialGradient) {
        const auto *rg = static_cast<const QRadialGradient *>(gradient);
        fill["type"_L1] = "GRADIENT_RADIAL"_L1;

        const qreal cx = rg->center().x();
        const qreal cy = rg->center().y();
        const qreal r = rg->radius();
        QJsonArray handles;
        handles.append(QJsonObject {
            {"x"_L1, w > 0 ? cx / w : 0.5},
            {"y"_L1, h > 0 ? cy / h : 0.5},
        });
        handles.append(QJsonObject {
            {"x"_L1, w > 0 ? (cx + r) / w : 1.0},
            {"y"_L1, h > 0 ? cy / h : 0.5},
        });
        handles.append(QJsonObject {
            {"x"_L1, w > 0 ? cx / w : 0.5},
            {"y"_L1, h > 0 ? (cy + r) / h : 1.0},
        });
        fill["gradientHandlePositions"_L1] = handles;
    } else if (gradient->type() == QGradient::ConicalGradient) {
        const auto *cg = static_cast<const QConicalGradient *>(gradient);
        fill["type"_L1] = "GRADIENT_ANGULAR"_L1;

        const qreal cx = cg->center().x();
        const qreal cy = cg->center().y();
        const qreal angle = cg->angle() * M_PI / 180.0;
        const qreal r = qMin(w, h) / 2.0;
        QJsonArray handles;
        handles.append(QJsonObject {
            {"x"_L1, w > 0 ? cx / w : 0.5},
            {"y"_L1, h > 0 ? cy / h : 0.5},
        });
        handles.append(QJsonObject {
            {"x"_L1, w > 0 ? (cx + r * std::cos(angle)) / w : 1.0},
            {"y"_L1, h > 0 ? (cy + r * std::sin(angle)) / h : 0.5},
        });
        fill["gradientHandlePositions"_L1] = handles;

        // Figma sweeps CW, Qt sweeps CCW: reverse stops
        QJsonArray reversedStops;
        for (int i = gradientStops.size() - 1; i >= 0; --i) {
            auto s = gradientStops[i].toObject();
            s["position"_L1] = 1.0 - s["position"_L1].toDouble();
            reversedStops.append(s);
        }
        fill["gradientStops"_L1] = reversedStops;
    }

    return QJsonArray { fill };
}

QString QPsdExporterFigmaPlugin::commandsToSvgPath(const QList<PathCommand> &commands)
{
    QString path;
    for (const auto &cmd : commands) {
        switch (cmd.type) {
        case PathCommand::MoveTo:
            path += u"M %1 %2 "_s.arg(cmd.x).arg(cmd.y);
            break;
        case PathCommand::LineTo:
            path += u"L %1 %2 "_s.arg(cmd.x).arg(cmd.y);
            break;
        case PathCommand::CubicTo:
            path += u"C %1 %2 %3 %4 %5 %6 "_s
                .arg(cmd.c1x).arg(cmd.c1y)
                .arg(cmd.c2x).arg(cmd.c2y)
                .arg(cmd.x).arg(cmd.y);
            break;
        case PathCommand::Close:
            path += u"Z "_s;
            break;
        }
    }
    return path.trimmed();
}

QJsonArray QPsdExporterFigmaPlugin::buildEffects(const QPsdAbstractLayerItem *item)
{
    QJsonArray effects;

    // Drop shadow
    const auto dropShadowInfo = parseDropShadow(item->dropShadow());
    if (dropShadowInfo) {
        const auto offset = dropShadowOffset(*dropShadowInfo);
        QJsonObject effect;
        effect["type"_L1] = "DROP_SHADOW"_L1;
        effect["visible"_L1] = true;
        effect["color"_L1] = colorToJson(dropShadowInfo->color);
        effect["offset"_L1] = QJsonObject {
            {"x"_L1, offset.x()},
            {"y"_L1, offset.y()},
        };
        effect["radius"_L1] = dropShadowInfo->blur;
        effect["spread"_L1] = dropShadowInfo->spread;
        effects.append(effect);
    }

    // Inner shadow
    const auto innerShadowInfo = parseDropShadow(item->innerShadow());
    if (innerShadowInfo) {
        const auto offset = dropShadowOffset(*innerShadowInfo);
        QJsonObject effect;
        effect["type"_L1] = "INNER_SHADOW"_L1;
        effect["visible"_L1] = true;
        effect["color"_L1] = colorToJson(innerShadowInfo->color);
        effect["offset"_L1] = QJsonObject {
            {"x"_L1, offset.x()},
            {"y"_L1, offset.y()},
        };
        effect["radius"_L1] = innerShadowInfo->blur;
        effects.append(effect);
    }

    // Layer blur
    if (item->layerBlur() > 0) {
        QJsonObject effect;
        effect["type"_L1] = "LAYER_BLUR"_L1;
        effect["visible"_L1] = true;
        effect["radius"_L1] = item->layerBlur();
        effects.append(effect);
    }

    return effects;
}

QJsonObject QPsdExporterFigmaPlugin::boundingBox(const QRect &rect)
{
    return QJsonObject {
        {"x"_L1, rect.x()},
        {"y"_L1, rect.y()},
        {"width"_L1, rect.width()},
        {"height"_L1, rect.height()},
    };
}

QString QPsdExporterFigmaPlugin::imageToBase64(const QImage &image)
{
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return QString::fromLatin1(data.toBase64());
}

// ─── Node Builders ────────────────────────────────────────────────────────

QJsonObject QPsdExporterFigmaPlugin::buildTextNode(const QPsdTextLayerItem *text, const QModelIndex &index) const
{
    Q_UNUSED(index)
    QJsonObject node;
    node["type"_L1] = "TEXT"_L1;
    node["name"_L1] = text->name();
    node["id"_L1] = QString::number(text->id());
    node["visible"_L1] = text->isVisible();
    node["absoluteBoundingBox"_L1] = boundingBox(text->rect());

    const auto optOpacity = displayOpacity(text);
    if (optOpacity)
        node["opacity"_L1] = *optOpacity;

    node["blendMode"_L1] = blendModeToFigma(text);

    // Characters (full text)
    const auto runs = text->runs();
    QString characters;
    for (const auto &run : runs)
        characters += run.text;
    node["characters"_L1] = characters;

    // Global style from first run
    if (!runs.isEmpty()) {
        const auto &firstRun = runs.first();
        QJsonObject style;
        style["fontFamily"_L1] = firstRun.originalFontName.isEmpty()
            ? firstRun.font.family() : firstRun.originalFontName;
        style["fontSize"_L1] = firstRun.font.pointSizeF();
        style["fontWeight"_L1] = static_cast<int>(firstRun.font.weight());
        if (firstRun.font.italic())
            style["italic"_L1] = true;
        if (firstRun.font.letterSpacing() != 0)
            style["letterSpacing"_L1] = firstRun.font.letterSpacing();
        if (firstRun.lineHeight > 0)
            style["lineHeightPx"_L1] = firstRun.lineHeight;

        // Text alignment
        style["textAlignHorizontal"_L1] = horizontalAlignmentString(
            firstRun.alignment,
            {"LEFT"_L1, "RIGHT"_L1, "CENTER"_L1, "JUSTIFIED"_L1});
        style["textAlignVertical"_L1] = verticalAlignmentString(
            firstRun.alignment,
            {"TOP"_L1, "BOTTOM"_L1, "CENTER"_L1});

        // Text auto-resize
        if (text->textType() == QPsdTextLayerItem::TextType::ParagraphText)
            style["textAutoResize"_L1] = "NONE"_L1;
        else
            style["textAutoResize"_L1] = "WIDTH_AND_HEIGHT"_L1;

        node["style"_L1] = style;

        // Fills from first run color
        node["fills"_L1] = solidFill(firstRun.color);
    }

    // Styled text segments
    QJsonArray segments;
    for (const auto &run : runs) {
        QJsonObject seg;
        seg["characters"_L1] = run.text;
        seg["fontFamily"_L1] = run.originalFontName.isEmpty()
            ? run.font.family() : run.originalFontName;
        seg["fontSize"_L1] = run.font.pointSizeF();
        seg["fontWeight"_L1] = static_cast<int>(run.font.weight());
        if (run.font.italic())
            seg["italic"_L1] = true;
        if (run.font.letterSpacing() != 0)
            seg["letterSpacing"_L1] = run.font.letterSpacing();
        if (run.lineHeight > 0)
            seg["lineHeightPx"_L1] = run.lineHeight;

        seg["fills"_L1] = solidFill(run.color);

        if (run.font.underline())
            seg["textDecoration"_L1] = "UNDERLINE"_L1;
        else if (run.font.strikeOut())
            seg["textDecoration"_L1] = "STRIKETHROUGH"_L1;

        segments.append(seg);
    }
    node["styledTextSegments"_L1] = segments;

    // Effects
    const auto effects = buildEffects(text);
    if (!effects.isEmpty())
        node["effects"_L1] = effects;

    return node;
}

QJsonObject QPsdExporterFigmaPlugin::buildShapeNode(const QPsdShapeLayerItem *shape, const QModelIndex &index) const
{
    const auto pathInfo = shape->pathInfo();
    const QRect rect = shape->rect();
    const QRectF bounds(0, 0, rect.width(), rect.height());

    QJsonObject node;
    node["name"_L1] = shape->name();
    node["id"_L1] = QString::number(shape->id());
    node["visible"_L1] = shape->isVisible();
    node["absoluteBoundingBox"_L1] = boundingBox(rect);

    const auto optOpacity = displayOpacity(shape);
    if (optOpacity)
        node["opacity"_L1] = *optOpacity;

    node["blendMode"_L1] = blendModeToFigma(shape);

    // Determine node type based on path info
    switch (pathInfo.type) {
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
        node["type"_L1] = "RECTANGLE"_L1;
        break;
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
        node["type"_L1] = "RECTANGLE"_L1;
        node["cornerRadius"_L1] = pathInfo.radius;
        node["rectangleCornerRadii"_L1] = QJsonArray {
            pathInfo.radius, pathInfo.radius,
            pathInfo.radius, pathInfo.radius
        };
        break;
    case QPsdAbstractLayerItem::PathInfo::Path:
    case QPsdAbstractLayerItem::PathInfo::None:
        node["type"_L1] = "VECTOR"_L1;
        break;
    }

    // What the Figma paints cannot carry is left out and reported (only for
    // a layer the export shows, like reportOmissions())
    const bool shown = isShown(model(), index);
    const auto omit = [&](const QString &attribute) {
        if (shown)
            reportUnsupported(shape, attribute);
    };

    // Fills. A gradient overlay effect replaces the fill (effectiveGradient());
    // qtpsd approximates a diamond one with a radial gradient, which Figma
    // would draw as a circle: leave it out and keep the layer's own fill.
    const QGradient *gradient = shape->gradient();
    if (gradient && enabledLayerEffects(shape).gradientOverlayType == "Dmnd") {
        omit(u"diamond gradient overlay effect"_s);
        gradient = nullptr;
    }
    const QBrush brush = shape->brush();
    if (!gradient)
        gradient = brush.gradient();
    if (gradient && gradient == brush.gradient() && isDiamondGradientFill(shape)) {
        // The vscg diamond gradient is approximated by a radial QGradient
        omit(u"diamond gradient fill"_s);
        node["fills"_L1] = QJsonArray {};
    } else if (gradient) {
        if (gradient->type() == QGradient::LinearGradient || gradient->type() == QGradient::RadialGradient
            || gradient->type() == QGradient::ConicalGradient) {
            node["fills"_L1] = gradientToFills(gradient, bounds, shape->gradientOpacity());
        } else {
            omit(u"gradient fill"_s);
            node["fills"_L1] = QJsonArray {};
        }
    } else if (brush.style() == Qt::TexturePattern) {
        // QPsdShapeLayerItem renders the diamond gradient fill (GdFl Dmnd)
        // into a texture; Figma has no diamond gradient and the texture is
        // not embedded (no image for a non-image layer)
        omit(isDiamondGradientFill(shape) ? u"diamond gradient fill"_s : u"pattern fill"_s);
        node["fills"_L1] = QJsonArray {};
    } else if (brush.style() != Qt::NoBrush) {
        node["fills"_L1] = brushToFills(brush, bounds, shape->fillOpacity());
    } else {
        const auto info = shape->record().additionalLayerInformation();
        if (!shape->vscgPatternId().isEmpty() || info.contains("PtFl"))
            omit(u"pattern fill"_s);
        else if (info.contains("GdFl"))
            omit(u"noise gradient fill"_s); // a gradient without colour stops
        node["fills"_L1] = QJsonArray {};
    }

    // Strokes
    if (shape->pen().style() != Qt::NoPen) {
        const auto pen = shape->pen();
        if (!shape->strokePatternId().isEmpty())
            omit(u"pattern stroke"_s);
        else if (pen.brush().gradient())
            omit(u"gradient stroke"_s);
        if (pen.style() != Qt::SolidLine) {
            // Figma strokeDashes: dash and gap lengths in pixels (Qt keeps
            // them in units of the stroke width)
            QJsonArray dashes;
            const qreal width = pen.widthF() > 0 ? pen.widthF() : 1.0;
            for (const qreal length : pen.dashPattern())
                dashes.append(length * width);
            if (!dashes.isEmpty())
                node["strokeDashes"_L1] = dashes;
            if (!qFuzzyIsNull(pen.dashOffset()))
                omit(u"dash offset"_s);
        }
        // Figma's defaults are strokeCap NONE and strokeJoin MITER
        switch (pen.capStyle()) {
        case Qt::RoundCap:
            node["strokeCap"_L1] = "ROUND"_L1;
            break;
        case Qt::SquareCap:
            node["strokeCap"_L1] = "SQUARE"_L1;
            break;
        default:
            break;
        }
        switch (pen.joinStyle()) {
        case Qt::RoundJoin:
            node["strokeJoin"_L1] = "ROUND"_L1;
            break;
        case Qt::BevelJoin:
            node["strokeJoin"_L1] = "BEVEL"_L1;
            break;
        default:
            break;
        }
        QJsonArray strokes;
        QColor strokeColor = pen.color();
        const qreal strokeAlpha = strokeColor.alphaF();
        strokeColor.setAlphaF(1.0);
        strokes.append(QJsonObject {
            {"type"_L1, "SOLID"_L1},
            {"color"_L1, colorToJson(strokeColor)},
            {"opacity"_L1, strokeAlpha},
            {"visible"_L1, true},
        });
        node["strokes"_L1] = strokes;
        node["strokeWeight"_L1] = pen.widthF();

        switch (shape->strokeAlignment()) {
        case QPsdShapeLayerItem::StrokeInside:
            node["strokeAlign"_L1] = "INSIDE"_L1;
            break;
        case QPsdShapeLayerItem::StrokeOutside:
            node["strokeAlign"_L1] = "OUTSIDE"_L1;
            break;
        case QPsdShapeLayerItem::StrokeCenter:
        default:
            node["strokeAlign"_L1] = "CENTER"_L1;
            break;
        }
    }

    // Fill geometry (SVG path data) for VECTOR types
    if (pathInfo.type == QPsdAbstractLayerItem::PathInfo::Path
        || pathInfo.type == QPsdAbstractLayerItem::PathInfo::None) {
        const auto commands = pathToCommands(pathInfo.path);
        const QString svgPath = commandsToSvgPath(commands);
        if (!svgPath.isEmpty()) {
            QJsonArray fillGeometry;
            // The fill rule matters only with several subpaths (a boolean
            // result with holes); Photoshop keeps it per path
            int subpaths = 0;
            for (const auto &cmd : commands)
                subpaths += cmd.type == PathCommand::MoveTo ? 1 : 0;
            const bool evenOdd = subpaths > 1 && pathInfo.path.fillRule() == Qt::OddEvenFill;
            fillGeometry.append(QJsonObject {
                {"path"_L1, svgPath},
                {"windingRule"_L1, evenOdd ? "EVENODD"_L1 : "NONZERO"_L1},
            });
            node["fillGeometry"_L1] = fillGeometry;
        }
    }

    // Effects
    const auto effects = buildEffects(shape);
    if (!effects.isEmpty())
        node["effects"_L1] = effects;

    return node;
}

QJsonObject QPsdExporterFigmaPlugin::buildImageNode(const QPsdImageLayerItem *image, const QModelIndex &index) const
{
    Q_UNUSED(index)
    QJsonObject node;
    node["type"_L1] = "RECTANGLE"_L1;
    node["name"_L1] = image->name();
    node["id"_L1] = QString::number(image->id());
    node["visible"_L1] = image->isVisible();
    node["absoluteBoundingBox"_L1] = boundingBox(image->rect());

    const auto optOpacity = displayOpacity(image);
    if (optOpacity)
        node["opacity"_L1] = *optOpacity;

    node["blendMode"_L1] = blendModeToFigma(image);

    // Image fill with imageRef
    const QString imageRef = QString::number(image->id());
    QJsonArray fills;
    fills.append(QJsonObject {
        {"type"_L1, "IMAGE"_L1},
        {"scaleMode"_L1, "FILL"_L1},
        {"imageRef"_L1, imageRef},
        {"visible"_L1, true},
    });
    node["fills"_L1] = fills;

    // Effects
    const auto effects = buildEffects(image);
    if (!effects.isEmpty())
        node["effects"_L1] = effects;

    return node;
}

QJsonObject QPsdExporterFigmaPlugin::buildFolderNode(const QPsdFolderLayerItem *folder,
                                                      const QModelIndex &index,
                                                      const QPsdExporterTreeItemModel *model,
                                                      QJsonObject &images) const
{
    QJsonObject node;
    node["name"_L1] = folder->name();
    node["id"_L1] = QString::number(folder->id());
    node["visible"_L1] = folder->isVisible();

    const auto optOpacity = displayOpacity(folder);
    if (optOpacity)
        node["opacity"_L1] = *optOpacity;

    node["blendMode"_L1] = blendModeToFigma(folder);

    const QRect artboardRect = folder->artboardRect();
    const bool isArtboard = artboardRect.isValid();

    if (isArtboard) {
        // Top-level frame (artboard)
        node["type"_L1] = "FRAME"_L1;
        node["absoluteBoundingBox"_L1] = boundingBox(artboardRect);

        // Background fill
        const QColor bg = folder->artboardBackground();
        if (bg.isValid() && bg.alpha() > 0) {
            node["fills"_L1] = solidFill(bg);
        }
        node["clipsContent"_L1] = true;
    } else {
        // Check if this folder has a vector mask (clip)
        const auto vectorMask = folder->vectorMask();
        if (vectorMask.type != QPsdAbstractLayerItem::PathInfo::None) {
            node["type"_L1] = "FRAME"_L1;
            node["absoluteBoundingBox"_L1] = boundingBox(folder->rect());
            node["clipsContent"_L1] = true;
            node["fills"_L1] = QJsonArray {};

            if (vectorMask.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle) {
                node["cornerRadius"_L1] = vectorMask.radius;
            }
        } else {
            node["type"_L1] = "GROUP"_L1;
            node["absoluteBoundingBox"_L1] = boundingBox(folder->rect());
        }
    }

    // Children (reversed: PSD model is top-to-bottom, Figma is bottom-to-top)
    QJsonArray children;
    const int childCount = model->rowCount(index);
    for (int i = childCount - 1; i >= 0; i--) {
        const auto childIndex = model->index(i, 0, index);
        QJsonObject child = buildNode(childIndex, model, images);
        if (!child.isEmpty())
            children.append(child);
    }
    node["children"_L1] = children;

    // Effects
    const auto effects = buildEffects(folder);
    if (!effects.isEmpty())
        node["effects"_L1] = effects;

    return node;
}

// ─── Recursive Node Builder ──────────────────────────────────────────────

QJsonObject QPsdExporterFigmaPlugin::buildNode(const QModelIndex &index,
                                                const QPsdExporterTreeItemModel *model,
                                                QJsonObject &images) const
{
    const auto *item = model->layerItem(index);
    if (!item)
        return {};

    const auto hint = model->layerHint(index);
    if (hint.type == QPsdExporterTreeItemModel::ExportHint::Skip)
        return {};

    reportOmissions(index, model);

    QJsonObject node;

    switch (item->type()) {
    case QPsdAbstractLayerItem::Text:
        node = buildTextNode(dynamic_cast<const QPsdTextLayerItem *>(item), index);
        break;
    case QPsdAbstractLayerItem::Shape:
        node = buildShapeNode(dynamic_cast<const QPsdShapeLayerItem *>(item), index);
        break;
    case QPsdAbstractLayerItem::Image: {
        const auto *imageItem = dynamic_cast<const QPsdImageLayerItem *>(item);
        node = buildImageNode(imageItem, index);

        // Store image data in the images section
        QImage qimage = imageItem->linkedImage();
        if (qimage.isNull())
            qimage = imageItem->image();
        if (!qimage.isNull()) {
            images[QString::number(imageItem->id())] = imageToBase64(qimage);
        }
        break;
    }
    case QPsdAbstractLayerItem::Folder:
        node = buildFolderNode(dynamic_cast<const QPsdFolderLayerItem *>(item), index, model, images);
        break;
    default:
        // Adjustment layers: Figma has no node for them (reportOmissions())
        break;
    }

    return node;
}

// What a Figma node of this exporter cannot carry, for a layer the export
// shows (hidden and skipped layers are not reported). Attribute names follow
// docs/export_unsupported_inventory.md and the other exporters.
void QPsdExporterFigmaPlugin::reportOmissions(const QModelIndex &index, const QPsdExporterTreeItemModel *model) const
{
    const auto *item = model->layerItem(index);
    if (!item || !isShown(model, index))
        return;

    // An adjustment layer changes the pixels below it; Figma has no node
    // for that, so nothing of it is emitted
    if (item->type() == QPsdAbstractLayerItem::Adjustment) {
        const auto *adjustment = dynamic_cast<const QPsdAdjustmentLayerItem *>(item);
        const QString kind = adjustment ? adjustmentKindName(adjustment->adjustmentKey()) : QString();
        reportUnsupported(item, kind.isEmpty() ? u"adjustment layer"_s : u"adjustment layer %1"_s.arg(kind));
        return;
    }
    if (item->type() != QPsdAbstractLayerItem::Text && item->type() != QPsdAbstractLayerItem::Shape
        && item->type() != QPsdAbstractLayerItem::Image && item->type() != QPsdAbstractLayerItem::Folder) {
        reportUnsupported(item, u"layer"_s);
        return;
    }

    // Blend modes Figma has (blendModeToFigma()) are native
    const auto blend = effectiveBlendMode(item);
    if (figmaBlendMode(blend).isEmpty()) {
        reportUnsupported(item, item->type() == QPsdAbstractLayerItem::Folder
                                    ? u"group blend mode %1"_s.arg(blendModeName(blend))
                                    : u"blend mode %1"_s.arg(blendModeName(blend)));
    }

    // A Figma node has no clipping mask: the layer is drawn unclipped
    if (item->record().clipping() == QPsdLayerRecord::NonBase) {
        if (const auto *gui = model->guiLayerTreeItemModel()) {
            const QModelIndex base = model->mapFromSource(gui->clippingMaskIndex(model->mapToSource(index)));
            if (base.isValid() && base != index)
                reportUnsupported(item, u"clipping mask"_s);
        }
    }
    // The raster layer mask is not applied, not even to the embedded image
    if (!item->layerMask().isNull())
        reportUnsupported(item, u"layer mask"_s);
    // The vector mask of a shape layer is its shape; a group's rectangle or
    // rounded rectangle mask is a clipping FRAME (buildFolderNode())
    const auto vectorMaskType = item->vectorMask().type;
    if (vectorMaskType != QPsdAbstractLayerItem::PathInfo::None && item->type() != QPsdAbstractLayerItem::Shape
        && (item->type() != QPsdAbstractLayerItem::Folder || vectorMaskType == QPsdAbstractLayerItem::PathInfo::Path))
        reportUnsupported(item, u"vector mask"_s);

    // Layer effects: buildEffects() writes one drop shadow, one inner shadow
    // and the layer blur; a shape's gradient overlay is its fill
    // (buildShapeNode()). Everything else is left out.
    const LayerEffects effects = enabledLayerEffects(item);
    for (int effect = 0; effect < LayerEffectCount; ++effect) {
        const int count = effects.count[effect];
        if (count == 0)
            continue;
        const QString name = QString::fromLatin1(layerEffectNames[effect]);
        if (effect == DropShadow || effect == InnerShadow) {
            const bool written = parseDropShadow(effect == DropShadow ? item->dropShadow() : item->innerShadow()).has_value();
            if (!written)
                reportUnsupported(item, name);
            else if (count > 1)
                reportUnsupported(item, u"multiple %1s"_s.arg(name));
            continue;
        }
        if (effect == GradientOverlay && item->type() == QPsdAbstractLayerItem::Shape && item->gradient())
            continue;
        reportUnsupported(item, name);
    }

    // With effects, displayOpacity() leaves the fill opacity out of the node
    // opacity (it must not fade the effects); a shape carries it in its
    // fills, a text or image node has nothing for it
    if ((item->type() == QPsdAbstractLayerItem::Text || item->type() == QPsdAbstractLayerItem::Image)
        && computeEffectiveOpacity(item).hasEffects && item->fillOpacity() < 1.0)
        reportUnsupported(item, u"fill opacity"_s);

    if (const auto *text = dynamic_cast<const QPsdTextLayerItem *>(item)) {
        for (const QString &attribute : figmaTextOmissions(text))
            reportUnsupported(item, attribute);
    }
}

// ─── Export Entry Point ──────────────────────────────────────────────────

bool QPsdExporterFigmaPlugin::exportTo(const QPsdExporterTreeItemModel *model,
                                        const QString &to,
                                        const ExportConfig &config) const
{
    Q_UNUSED(config)
    setModel(model);
    beginUnsupportedReport({}); // file export: no export root for the report file

    QJsonObject images;

    // Build top-level children (reversed: PSD model is top-to-bottom, Figma is bottom-to-top)
    QJsonArray topChildren;
    QModelIndex rootIndex;
    const int topCount = model->rowCount(rootIndex);
    for (int i = topCount - 1; i >= 0; i--) {
        const auto childIndex = model->index(i, 0, rootIndex);
        QJsonObject child = buildNode(childIndex, model, images);
        if (!child.isEmpty())
            topChildren.append(child);
    }

    // Wrap in CANVAS → DOCUMENT structure
    QJsonObject canvas;
    canvas["type"_L1] = "CANVAS"_L1;
    canvas["name"_L1] = "Page 1"_L1;
    canvas["children"_L1] = topChildren;

    QJsonObject document;
    document["type"_L1] = "DOCUMENT"_L1;
    document["children"_L1] = QJsonArray { canvas };

    QJsonObject root;
    root["document"_L1] = document;

    if (!images.isEmpty())
        root["images"_L1] = images;

    QJsonDocument doc;
    doc.setObject(root);

    QFile file(to);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(doc.toJson());
    file.close();
    return true;
}

QT_END_NAMESPACE

#include "figma.moc"
