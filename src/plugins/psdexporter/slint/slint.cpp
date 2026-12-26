// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtPsdExporter/qpsdimagestore.h>

#include <QtCore/QCborMap>
#include <QtCore/QDir>

#include <optional>
#include <QtGui/QBrush>
#include <QtCore/QtMath>
#include <QtGui/QFontMetrics>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>

#include <cmath>

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/qpsdbevleffect.h>
#include <QtPsdCore/qpsdiglweffect.h>
#include <QtPsdCore/qpsdoglweffect.h>
#include <QtPsdCore/qpsdshadoweffect.h>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdBorder>

QT_BEGIN_NAMESPACE

// Whole pixels; left for text metrics (font-size, letter-spacing) and
// shadow offsets and blur. Geometry and stroke lengths use slintLength().
#define ARGF(x) arg(qRound(x))

// A path coordinate (MoveTo, LineTo, CubicTo) as written: up to 3 decimals,
// trailing zeros trimmed, C locale. Rounding to whole pixels (ARGF) made
// detailed paths coarse and stair-stepped; 3 decimals also turn float noise
// such as 120.999992 back into 121.
static QString slintPathNumber(qreal v)
{
    QString s = QString::number(v, 'f', 3);
    if (s.contains(u'.')) {
        while (s.endsWith(u'0'))
            s.chop(1);
        if (s.endsWith(u'.'))
            s.chop(1);
    }
    if (s == QLatin1String("-0"))
        s = QStringLiteral("0");
    return s;
}

// A length in px as written: slintPathNumber() with the unit. A whole value
// stays an integer as before ARGF was replaced ("10px"); a fractional one
// (a Figma bar at x 20.75, a 1.5px stroke, half of a centred stroke) keeps
// up to 3 decimals instead of being rounded to a whole pixel.
static QString slintLength(qreal v)
{
    return slintPathNumber(v) + "px"_L1;
}

// A stroke width from the pen's real width (QPen::width() is an int, so a
// 1.5px stroke became 2px). minimumOne keeps the 1px floor that the
// Rectangle border and the elliptic Path had through computeStrokeWidth();
// the shared helper is left alone because LVGL uses it too.
static qreal slintStrokeWidth(const QPen &pen, qreal unitScale, bool minimumOne)
{
    const qreal w = pen.widthF() * unitScale;
    return minimumOne ? qMax<qreal>(1.0, w) : w;
}

// Slint uses CSS-style #rrggbbaa (alpha at end), not Qt's #aarrggbb
// Numeric font-weight for a text run: 700 for faux bold, otherwise the font's
// own weight unless it is 400 (Regular) or unset (0).
// Returns 0 when no font-weight should be written.
static int slintFontWeight(const QPsdTextLayerItem::Run &run)
{
    if (run.fauxBold)
        return 700;
    const int w = run.font.weight();
    if (w <= 0)
        return run.font.bold() ? 700 : 0;
    return w != 400 ? w : 0;
}

static QString colorToSlint(const QColor &color)
{
    if (color.alpha() == 255)
        return color.name();
    return QStringLiteral("#%1%2%3%4")
        .arg(color.red(), 2, 16, QChar('0'))
        .arg(color.green(), 2, 16, QChar('0'))
        .arg(color.blue(), 2, 16, QChar('0'))
        .arg(color.alpha(), 2, 16, QChar('0'));
}

// What Slint draws natively: Normal blending only, no adjustment layers, no
// clipping masks, no layer masks on vector elements, texts or groups, vector
// masks only as a (rounded) rectangular clip (slintMaskClip), and of the layer
// effects only a drop shadow on rectangles and texts and the stroke of an
// image layer. What Slint cannot draw stays unsupported: the layer keeps its
// native element, only the attribute is left out and reported
// (reportUnsupported). Nothing is baked from the Photoshop-merged composite.

namespace {

// One enabled layer effect of a layer
enum class SlintEffect {
    DropShadow, InnerShadow, OuterGlow, InnerGlow, BevelEmboss, Satin,
    ColorOverlay, GradientOverlay, PatternOverlay, Stroke,
};

QString slintEffectName(SlintEffect effect)
{
    switch (effect) {
    case SlintEffect::DropShadow: return u"drop shadow effect"_s;
    case SlintEffect::InnerShadow: return u"inner shadow effect"_s;
    case SlintEffect::OuterGlow: return u"outer glow effect"_s;
    case SlintEffect::InnerGlow: return u"inner glow effect"_s;
    case SlintEffect::BevelEmboss: return u"bevel and emboss effect"_s;
    case SlintEffect::Satin: return u"satin effect"_s;
    case SlintEffect::ColorOverlay: return u"color overlay effect"_s;
    case SlintEffect::GradientOverlay: return u"gradient overlay effect"_s;
    case SlintEffect::PatternOverlay: return u"pattern overlay effect"_s;
    case SlintEffect::Stroke: return u"stroke effect"_s;
    }
    return {};
}

// The enabled layer effects (lmfx, lfx2 or the legacy lrFX), each kind once,
// in Photoshop's panel order. The parsed effect values of the layer item are
// added too, for layers that do not come from a PSD file.
QList<SlintEffect> slintLayerEffects(const QPsdAbstractLayerItem *item)
{
    QList<SlintEffect> ret;
    if (!item)
        return ret;
    const auto add = [&ret](SlintEffect e) {
        if (!ret.contains(e))
            ret.append(e);
    };
    const auto info = item->record().additionalLayerInformation();
    QByteArray key;
    if (info.contains("lmfx"))
        key = "lmfx";
    else if (info.contains("lfx2"))
        key = "lfx2";
    bool effectsVisible = true;
    if (!key.isEmpty()) {
        const QVariant v = info.value(key);
        const auto fx = v.canConvert<QPsdDescriptor>() ? v.value<QPsdDescriptor>().data()
                                                       : QHash<QByteArray, QVariant>();
        effectsVisible = fx.value("masterFXSwitch", true).toBool();
        if (key == "lmfx"_ba && info.contains("lfx2")) {
            const QVariant l = info.value("lfx2");
            if (l.canConvert<QPsdDescriptor>()
                && !l.value<QPsdDescriptor>().data().value("masterFXSwitch", true).toBool())
                effectsVisible = false;
        }
        struct Kind {
            const char *single;
            const char *multi;
            SlintEffect effect;
            bool enabledByDefault;
        };
        static const Kind kinds[] = {
            { "DrSh", "dropShadowMulti", SlintEffect::DropShadow, true },
            { "IrSh", "innerShadowMulti", SlintEffect::InnerShadow, false },
            { "OrGl", nullptr, SlintEffect::OuterGlow, false },
            { "IrGl", nullptr, SlintEffect::InnerGlow, false },
            { "ebbl", nullptr, SlintEffect::BevelEmboss, false },
            { "ChFX", nullptr, SlintEffect::Satin, false },
            { "SoFi", "solidFillMulti", SlintEffect::ColorOverlay, false },
            { "GrFl", "gradientFillMulti", SlintEffect::GradientOverlay, false },
            { "patternFill", nullptr, SlintEffect::PatternOverlay, false },
            { "FrFX", "frameFXMulti", SlintEffect::Stroke, false },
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
    if (key.isEmpty()) for (const QVariant &v : item->effects()) {
        if (v.metaType() == QMetaType::fromType<QPsdShadowEffect>()) {
            const auto e = v.value<QPsdShadowEffect>();
            if (e.isEnabled())
                add(e.type() == QPsdAbstractEffect::InnerShadow ? SlintEffect::InnerShadow : SlintEffect::DropShadow);
        } else if (v.metaType() == QMetaType::fromType<QPsdIglwEffect>()) {
            if (v.value<QPsdIglwEffect>().isEnabled())
                add(SlintEffect::InnerGlow);
        } else if (v.metaType() == QMetaType::fromType<QPsdOglwEffect>()) {
            if (v.value<QPsdOglwEffect>().isEnabled())
                add(SlintEffect::OuterGlow);
        } else if (v.metaType() == QMetaType::fromType<QPsdBevlEffect>()) {
            if (v.value<QPsdBevlEffect>().isEnabled())
                add(SlintEffect::BevelEmboss);
        } else if (v.metaType() == QMetaType::fromType<QPsdSofiEffect>()) {
            if (v.value<QPsdSofiEffect>().isEnabled())
                add(SlintEffect::ColorOverlay);
        }
    }
    if (!item->dropShadow().isEmpty())
        add(SlintEffect::DropShadow);
    if (!item->innerShadow().isEmpty())
        add(SlintEffect::InnerShadow);
    if (!item->innerGlow().isEmpty())
        add(SlintEffect::InnerGlow);
    if (!item->satin().isEmpty())
        add(SlintEffect::Satin);
    if (item->hasGradientOverlay())
        add(SlintEffect::GradientOverlay);
    if (item->patternFill())
        add(SlintEffect::PatternOverlay);
    if (!item->borders().isEmpty())
        add(SlintEffect::Stroke);
    return ret;
}

// Photoshop's name of a blend mode, as in its Layers panel
QString slintBlendName(QPsdBlend::Mode mode)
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

bool slintIsPlainBlend(QPsdBlend::Mode mode)
{
    return mode == QPsdBlend::Normal || mode == QPsdBlend::PassThrough || mode == QPsdBlend::Invalid;
}

// Photoshop's name of an adjustment layer kind (additional layer information key)
QString slintAdjustmentName(const QByteArray &key)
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

// A vector mask Slint clips to natively: a Rectangle with clip: true at the
// mask's rect, with border-radius or the four border-*-radius properties.
// rect is relative to the layer's rect().topLeft(), like the mask itself.
struct SlintClip {
    QRectF rect;
    qreal radii[4] = { 0, 0, 0, 0 }; // top-left, top-right, bottom-right, bottom-left
};

// A Path mask that is an axis-aligned rectangle with circular corners of
// (possibly different) radii: a rounded rectangle with per-corner radii (the
// Figma importer's rectangleCornerRadii clip), a circle (a square with radius
// half its side) or a plain rectangle. The radii are read from the end points
// of the path segments on the bounding box edges; the path is accepted only if
// it covers the same area as that rounded rectangle, sampled on a grid and
// more finely in the corners. Anything else (a triangle, a chamfer, an
// elliptical corner, a hole) is not.
std::optional<SlintClip> slintRoundedRectFromPath(const QPainterPath &path)
{
    if (path.isEmpty())
        return std::nullopt;
    const QRectF box = path.boundingRect();
    if (box.width() < 1 || box.height() < 1)
        return std::nullopt;
    constexpr qreal onEdge = 0.25;
    QList<QPointF> ends; // end points of the segments
    for (int i = 0; i < path.elementCount(); ++i) {
        const auto e = path.elementAt(i);
        const bool curveEnd = e.type == QPainterPath::CurveToDataElement
            && (i + 1 == path.elementCount()
                || path.elementAt(i + 1).type != QPainterPath::CurveToDataElement);
        if (e.isMoveTo() || e.isLineTo() || curveEnd)
            ends.append(QPointF(e.x, e.y));
    }
    qreal topMin = qInf(), topMax = -qInf(), bottomMin = qInf(), bottomMax = -qInf();
    qreal leftMin = qInf(), leftMax = -qInf(), rightMin = qInf(), rightMax = -qInf();
    for (const QPointF &p : ends) {
        if (qAbs(p.y() - box.top()) <= onEdge) {
            topMin = qMin(topMin, p.x());
            topMax = qMax(topMax, p.x());
        }
        if (qAbs(p.y() - box.bottom()) <= onEdge) {
            bottomMin = qMin(bottomMin, p.x());
            bottomMax = qMax(bottomMax, p.x());
        }
        if (qAbs(p.x() - box.left()) <= onEdge) {
            leftMin = qMin(leftMin, p.y());
            leftMax = qMax(leftMax, p.y());
        }
        if (qAbs(p.x() - box.right()) <= onEdge) {
            rightMin = qMin(rightMin, p.y());
            rightMax = qMax(rightMax, p.y());
        }
    }
    if (!qIsFinite(topMin) || !qIsFinite(bottomMin) || !qIsFinite(leftMin) || !qIsFinite(rightMin))
        return std::nullopt;
    // Each corner's radius along its horizontal and its vertical edge
    const qreal along[4][2] = {
        { topMin - box.left(), leftMin - box.top() },
        { box.right() - topMax, rightMin - box.top() },
        { box.right() - bottomMax, box.bottom() - rightMax },
        { bottomMin - box.left(), box.bottom() - leftMax },
    };
    SlintClip clip;
    clip.rect = box;
    for (int c = 0; c < 4; ++c) {
        const qreal h = along[c][0];
        const qreal v = along[c][1];
        if (h < -onEdge || v < -onEdge || qAbs(h - v) > qMax<qreal>(0.5, 0.02 * qMax(h, v)))
            return std::nullopt; // not a circular corner
        clip.radii[c] = (h + v) / 2 < 0.5 ? 0 : (h + v) / 2;
    }
    const qreal *r = clip.radii;
    if (r[0] + r[1] > box.width() + 1 || r[3] + r[2] > box.width() + 1
        || r[0] + r[3] > box.height() + 1 || r[1] + r[2] > box.height() + 1)
        return std::nullopt;

    // The rounded rectangle these radii describe
    QPainterPath shape;
    const qreal x0 = box.left(), y0 = box.top(), x1 = box.right(), y1 = box.bottom();
    shape.moveTo(x0 + r[0], y0);
    shape.lineTo(x1 - r[1], y0);
    if (r[1] > 0)
        shape.arcTo(x1 - 2 * r[1], y0, 2 * r[1], 2 * r[1], 90, -90);
    shape.lineTo(x1, y1 - r[2]);
    if (r[2] > 0)
        shape.arcTo(x1 - 2 * r[2], y1 - 2 * r[2], 2 * r[2], 2 * r[2], 0, -90);
    shape.lineTo(x0 + r[3], y1);
    if (r[3] > 0)
        shape.arcTo(x0, y1 - 2 * r[3], 2 * r[3], 2 * r[3], 270, -90);
    shape.lineTo(x0, y0 + r[0]);
    if (r[0] > 0)
        shape.arcTo(x0, y0, 2 * r[0], 2 * r[0], 180, -90);
    shape.closeSubpath();

    // Points where the two disagree must lie on the outline (within tolerance)
    constexpr qreal tolerance = 1.0;
    const auto agrees = [&](const QPointF &p) {
        const bool in = shape.contains(p);
        if (path.contains(p) == in)
            return true;
        for (const QPointF d : { QPointF(tolerance, 0), QPointF(-tolerance, 0),
                                 QPointF(0, tolerance), QPointF(0, -tolerance) }) {
            if (shape.contains(p + d) != in)
                return true;
        }
        return false;
    };
    constexpr int steps = 48;
    for (int i = 0; i <= steps; ++i) {
        for (int j = 0; j <= steps; ++j) {
            if (!agrees(QPointF(x0 + box.width() * i / steps, y0 + box.height() * j / steps)))
                return std::nullopt;
        }
    }
    // The corner squares, where a chamfer or an elliptical corner differs
    const QPointF cornerOrigin[4] = { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } };
    const QPointF inward[4] = { { 1, 1 }, { -1, 1 }, { -1, -1 }, { 1, -1 } };
    constexpr int cornerSteps = 16;
    for (int c = 0; c < 4; ++c) {
        if (r[c] <= 0)
            continue;
        for (int i = 0; i <= cornerSteps; ++i) {
            for (int j = 0; j <= cornerSteps; ++j) {
                const QPointF p = cornerOrigin[c]
                    + QPointF(inward[c].x() * r[c] * i / cornerSteps, inward[c].y() * r[c] * j / cornerSteps);
                if (!agrees(p))
                    return std::nullopt;
            }
        }
    }
    return clip;
}

// The vector mask of a layer as a native Slint clip, if Slint can express it:
// a Rectangle, a RoundedRectangle (a circle is one with radius half its side)
// or a Path that is a rounded rectangle with per-corner radii
// (slintRoundedRectFromPath). Shape layers are not clipped: their vector mask
// is their geometry.
std::optional<SlintClip> slintMaskClip(const QPsdAbstractLayerItem *item)
{
    if (item->type() == QPsdAbstractLayerItem::Shape)
        return std::nullopt;
    const auto mask = item->vectorMask();
    switch (mask.type) {
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
        if (mask.radius <= 0 && !mask.rect.isEmpty()) {
            SlintClip clip;
            clip.rect = mask.rect;
            return clip;
        }
        break;
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
        if (mask.radius > 0 && !mask.rect.isEmpty()) {
            SlintClip clip;
            clip.rect = mask.rect;
            for (qreal &radius : clip.radii)
                radius = mask.radius;
            return clip;
        }
        break;
    case QPsdAbstractLayerItem::PathInfo::Path:
        return slintRoundedRectFromPath(mask.path);
    default:
        break;
    }
    return std::nullopt;
}

// A vector mask that clips the whole group: the group's own element gets
// clip: true and the radii (outputFolder)
bool slintFolderClips(const QPsdAbstractLayerItem *item)
{
    const auto clip = slintMaskClip(item);
    return clip && clip->rect.topLeft() == QPointF(0, 0)
        && clip->rect.size() == QSizeF(item->rect().size());
}

// The folder of the component master named name (componentName(), set by
// the Figma importer on a COMPONENT), depth first
QModelIndex slintComponentMaster(const QPsdExporterTreeItemModel *model, const QString &name,
                                 const QModelIndex &parent = {})
{
    for (int i = 0; i < model->rowCount(parent); ++i) {
        const QModelIndex index = model->index(i, 0, parent);
        const auto *item = model->layerItem(index);
        if (!item || item->type() != QPsdAbstractLayerItem::Folder)
            continue;
        if (item->componentName() == name)
            return index;
        const QModelIndex found = slintComponentMaster(model, name, index);
        if (found.isValid())
            return found;
    }
    return {};
}

// A pen Slint can draw: a plain colour (no gradient, no texture)
bool slintPlainPen(const QPen &pen)
{
    return pen.style() != Qt::NoPen && !pen.brush().gradient()
        && pen.brush().style() != Qt::TexturePattern;
}

// A rotated text that Slint draws natively with transform-rotation: its
// transform() is a rotation with at most a uniform scale, and bounds() is the
// unrotated text box in text space, i.e. transform() maps bounds() onto the
// layer's rect() (rotated texts of the Figma importer). The text box is
// bounds() scaled by the uniform scale, its top-left corner lands on
// transform().map(bounds().topLeft()) and it turns by rotationAngle() about
// that corner. Rotated PSD texts carry their document-space bounding box in
// bounds() instead, do not pass the test and keep their output (the text
// transform is reported as omitted).
struct SlintTextRotation {
    QPointF topLeft; // document coordinates
    QSizeF size;
    qreal angle = 0; // degrees, clockwise on screen
};

std::optional<SlintTextRotation> slintTextRotation(const QPsdTextLayerItem *text)
{
    const QTransform t = text->transform();
    if (qAbs(t.m12()) <= 0.001 && qAbs(t.m21()) <= 0.001)
        return std::nullopt;
    // Rotation and uniform scale only: m11 == m22, m12 == -m21
    const qreal scale = std::hypot(t.m11(), t.m12());
    if (scale <= 0 || qAbs(t.m11() - t.m22()) > 0.001 * scale
        || qAbs(t.m12() + t.m21()) > 0.001 * scale)
        return std::nullopt;
    const QRectF bounds = text->bounds();
    if (bounds.isEmpty())
        return std::nullopt;
    const QRectF mapped = t.mapRect(bounds);
    const QRectF rect(text->rect()); // QRectF: right() is left() + width()
    constexpr qreal tolerance = 1.5; // rect() is whole pixels
    if (qAbs(mapped.left() - rect.left()) > tolerance || qAbs(mapped.top() - rect.top()) > tolerance
        || qAbs(mapped.right() - rect.right()) > tolerance
        || qAbs(mapped.bottom() - rect.bottom()) > tolerance)
        return std::nullopt;
    return SlintTextRotation { t.map(bounds.topLeft()), bounds.size() * scale, text->rotationAngle() };
}

} // namespace

class QPsdExporterSlintPlugin : public QPsdExporterPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdExporterFactoryInterface" FILE "slint.json")
public:
    int priority() const override { return 10; }
    QIcon icon() const override {
        return QIcon(":/slint/slint.png");
    }
    QString name() const override {
        return tr("&Slint");
    }
    ExportType exportType() const override { return QPsdExporterPlugin::Directory; }

    bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const override;

private:
    struct Element {
        QString type;
        QString id;
        QVariantHash properties;
        QList<Element> children;
    };

    using ImportData = QHash<QString, QSet<QString>>;
    struct Export {
        QString type;
        QString id;
        QString name;
        QVariant value;
    };
    using ExportData = QList<Export>;
    bool traverseTree(const QModelIndex &index, Element *, ImportData *, ExportData *, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> = std::nullopt) const;
    bool converTo(Element *element, ImportData *imports, const QPsdExporterTreeItemModel::ExportHint &hint) const;
    bool outputPath(const QPainterPath &path, Element *element) const;

    bool outputRect(const QRectF &rect, Element *element, bool skipEmpty = false) const;
    bool outputBase(const QModelIndex &index, Element *element, ImportData *imports, QRect rectBounds = {}) const;
    bool outputFolder(const QModelIndex &folderIndex, Element *element, ImportData *imports, ExportData *exports) const;
    bool outputText(const QModelIndex &textIndex, Element *element, ImportData *imports) const;
    bool outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports, const QString &base = u"Rectangle"_s) const;
    bool outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const;
    void outputClip(const SlintClip &clip, Element *element) const;
    void wrapInClip(const QModelIndex &index, const SlintClip &clip, Element *element) const;
    // What the output functions drew of the current layer's attributes,
    // reset by traverseTree() for every layer it emits
    struct Drawn {
        bool dropShadow = false; // a drop shadow on a Rectangle or Text
        bool stroke = false;     // the stroke effect as a border
        bool groupClip = false;  // the vector mask drawn as a native clip
    };
    mutable Drawn drawn;
    // Inside the master content of an instance (outputFolder): the content
    // is a second copy, so its export ids are left out
    mutable int inlinedInstanceDepth = 0;
    void reportOmissions(const QModelIndex &index) const;
    void reportTextOmissions(const QPsdTextLayerItem *text) const;
    void reportShapeOmissions(const QPsdShapeLayerItem *shape) const;

    bool saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const;
};

bool QPsdExporterSlintPlugin::exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const
{
    if (!initializeExport(model, to, config)) {
        return false;
    }

    ImportData imports;
    ExportData exports;

    Element window;
    window.type = "Window";
    outputRect(QRect { QPoint { 0, 0 }, canvasSize() }, &window);
    window.properties.insert("title", "\"\""_L1);

    for (int i = model->rowCount(QModelIndex {}) - 1; i >= 0; i--) {
        QModelIndex childIndex = model->index(i, 0, QModelIndex {});
        if (!traverseTree(childIndex, &window, &imports, &exports, std::nullopt))
            return false;
    }

    // Flattened PSD fallback: if no layers were produced, use the merged image
    if (window.children.isEmpty()) {
        const QImage merged = model->guiLayerTreeItemModel()->mergedImage();
        if (!merged.isNull()) {
            imageStore = QPsdImageStore(dir, "images"_L1);
            const QString name = imageStore.save("merged.png"_L1, merged, "PNG");
            Element img;
            img.type = "Image";
            outputRect(QRect { QPoint { 0, 0 }, canvasSize() }, &img);
            img.properties.insert("source", u"@image-url(\"images/%1\")"_s.arg(name));
            img.properties.insert("image-fit", "contain");
            window.children.append(img);
        }
    }

    return saveTo("MainWindow", &window, imports, exports);
}

bool QPsdExporterSlintPlugin::outputBase(const QModelIndex &index, Element *element, ImportData *imports, QRect rectBounds) const
{
    Q_UNUSED(imports);
    QRect rect = computeBaseRect(index, rectBounds);
    if (auto opac = displayOpacity(model()->layerItem(index)))
        element->properties.insert("opacity", *opac);
    outputRect(rect, element, true);

    return true;
};

bool QPsdExporterSlintPlugin::outputRect(const QRectF &rect, Element *element, bool skipEmpty) const
{
    element->properties.insert("x", slintLength(rect.x() * horizontalScale));
    element->properties.insert("y", slintLength(rect.y() * verticalScale));
    if (rect.isEmpty() && skipEmpty)
        return true;
    element->properties.insert("width", slintLength(rect.width() * horizontalScale));
    element->properties.insert("height", slintLength(rect.height() * verticalScale));
    return true;
}

// clip: true and the clip's corner radii on a Rectangle: border-radius when
// all four are the same, the border-*-radius properties otherwise
void QPsdExporterSlintPlugin::outputClip(const SlintClip &clip, Element *element) const
{
    const qreal *r = clip.radii;
    if (r[0] == r[1] && r[1] == r[2] && r[2] == r[3]) {
        if (r[0] > 0)
            element->properties.insert("border-radius", slintLength(r[0] * horizontalScale));
    } else {
        element->properties.insert("border-top-left-radius", slintLength(r[0] * horizontalScale));
        element->properties.insert("border-top-right-radius", slintLength(r[1] * horizontalScale));
        element->properties.insert("border-bottom-right-radius", slintLength(r[2] * horizontalScale));
        element->properties.insert("border-bottom-left-radius", slintLength(r[3] * horizontalScale));
    }
    element->properties.insert("clip", true);
}

// Puts the layer's element into a clipping Rectangle at the mask's rect: the
// wrapper sits where the mask is in the parent element, the element keeps its
// place relative to the layer origin inside it.
void QPsdExporterSlintPlugin::wrapInClip(const QModelIndex &index, const SlintClip &clip, Element *element) const
{
    // The layer origin (rect().topLeft(), which the mask is relative to) in
    // the parent element
    const QPointF origin = computeBaseRect(index).topLeft();
    const QRectF rect = clip.rect.translated(origin);
    const auto coordinate = [element](const char *name) {
        QString value = element->properties.value(QLatin1String(name)).toString();
        value.chop(2); // px
        return value.toDouble();
    };
    const qreal x = coordinate("x");
    const qreal y = coordinate("y");
    Element wrapper;
    wrapper.type = "Rectangle"_L1;
    outputRect(rect, &wrapper);
    outputClip(clip, &wrapper);
    // Relative to the wrapper as written (outputRect: up to 3 decimals)
    element->properties.insert("x", slintLength(x - slintPathNumber(rect.x() * horizontalScale).toDouble()));
    element->properties.insert("y", slintLength(y - slintPathNumber(rect.y() * verticalScale).toDouble()));
    wrapper.children.append(*element);
    *element = wrapper;
}

bool QPsdExporterSlintPlugin::outputFolder(const QModelIndex &folderIndex, Element *element, ImportData *imports, ExportData *exports) const
{
    const auto *folder = dynamic_cast<const QPsdFolderLayerItem *>(model()->layerItem(folderIndex));
    if (element->type.isEmpty())
        element->type = "Rectangle"_L1;
    if (!outputBase(folderIndex, element, imports))
        return false;

    const auto *folderItem = model()->layerItem(folderIndex);
    // A mask covering the whole group clips the group's own element; Slint
    // clips a Rectangle to its own border radii natively. A smaller mask is
    // a wrapping element (wrapInClip, traverseTree).
    if (slintFolderClips(folderItem))
        outputClip(*slintMaskClip(folderItem), element);

    if (folder->artboardRect().isValid() && folder->artboardBackground() != Qt::transparent) {
        Element artboard;
        artboard.type = "Rectangle"_L1;
        QRect bgRect(QPoint(0, 0), folder->artboardRect().size());
        outputRect(bgRect, &artboard);
        artboard.properties.insert("background"_L1, folder->artboardBackground().name());
        element->children.append(artboard);
    }

    for (int i = model()->rowCount(folderIndex) - 1; i >= 0; i--) {
        QModelIndex childIndex = model()->index(i, 0, folderIndex);
        if (!traverseTree(childIndex, element, imports, exports, std::nullopt))
            return false;
    }

    // A Figma INSTANCE that draws exactly its master keeps no children, only
    // a reference to the master (referencedComponent). The MainWindow draws
    // every frame of the page inline, the master too, so the instance draws
    // the master's content inline as well: its background and its children,
    // placed relative to the master as they are relative to the instance.
    // The copy gets no export ids (they would repeat the master's).
    if (!folderItem->referencedComponent().isEmpty() && model()->rowCount(folderIndex) == 0) {
        const QModelIndex master = slintComponentMaster(model(), folderItem->referencedComponent());
        if (!master.isValid()) {
            qWarning() << folderItem->name() << ": component" << folderItem->referencedComponent()
                       << "is not in the document; the instance content is not drawn";
            return true;
        }
        const auto *masterFolder = dynamic_cast<const QPsdFolderLayerItem *>(model()->layerItem(master));
        if (masterFolder && masterFolder->artboardRect().isValid()
            && masterFolder->artboardBackground() != Qt::transparent) {
            Element background;
            background.type = "Rectangle"_L1;
            outputRect(QRect(QPoint(0, 0), folderItem->rect().size()), &background);
            background.properties.insert("background"_L1, masterFolder->artboardBackground().name());
            element->children.append(background);
        }
        ExportData copyExports;
        ++inlinedInstanceDepth;
        bool ok = true;
        for (int i = model()->rowCount(master) - 1; ok && i >= 0; i--)
            ok = traverseTree(model()->index(i, 0, master), element, imports, &copyExports, std::nullopt);
        --inlinedInstanceDepth;
        if (!ok)
            return false;
    }
    return true;
};

bool QPsdExporterSlintPlugin::traverseTree(const QModelIndex &index, Element *parent, ImportData *imports, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload) const
{
    const QPsdAbstractLayerItem *item = model()->layerItem(index);
    const auto hint = model()->layerHint(index);
    const auto id = inlinedInstanceDepth > 0 ? QString() : toKebabCase(hint.id);
    auto type = hint.type;
    if (hintOverload.has_value()) {
        type = *hintOverload;
    }

    // Layer is consumed by a Native Button's textSource/imageSource; the
    // button emits its content, so don't emit this layer standalone.
    if (isMergedSource(index))
        return true;

    switch (type) {
    case QPsdExporterTreeItemModel::ExportHint::Embed: {
        Element element;
        element.id = id;
        outputBase(index, &element, imports);
        bool generated = false;
        drawn = {};
        // A vector mask Slint expresses: the group's own element clips
        // (outputFolder) when the mask covers the whole group, otherwise the
        // layer's element is wrapped in a clipping Rectangle (wrapInClip)
        const auto maskClip = slintMaskClip(item);
        const bool wrapClip = maskClip && !(item->type() == QPsdAbstractLayerItem::Folder && slintFolderClips(item));
        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            // Reported before the children, which reset drawn
            drawn.groupClip = maskClip.has_value();
            reportOmissions(index);
            if (!id.isEmpty()) {
                generated = outputFolder(index, &element, imports, exports);
            } else {
                // A clipped folder keeps its element: flattening would drop the clip
                const bool needsClip = maskClip.has_value();
                if (needsClip) {
                    generated = outputFolder(index, &element, imports, exports);
                } else {
                    // Check if folder needs wrapping for opacity/visibility
                    const bool needsWrapper = displayOpacity(item).has_value()
                        || !hint.visible || !item->isVisible();
                    // A folder with a real rect (Figma frames and groups) positions its
                    // children; flattening would drop that offset, so keep it as a plain
                    // positioned element. PSD group records have an empty rect.
                    const bool hasOffsetRect = !item->rect().isEmpty();
                    if (needsWrapper || hasOffsetRect) {
                        generated = outputFolder(index, &element, imports, exports);
                    } else {
                        // Flatten into parent: just add artboard background and children
                        const auto *f = dynamic_cast<const QPsdFolderLayerItem *>(item);
                        if (f && f->artboardRect().isValid() && f->artboardBackground() != Qt::transparent) {
                            Element artboard;
                            artboard.type = "Rectangle"_L1;
                            QRect bgRect = computeBaseRect(index);
                            outputRect(bgRect, &artboard);
                            artboard.properties.insert("background"_L1, f->artboardBackground().name());
                            parent->children.append(artboard);
                        }
                        for (int i = model()->rowCount(index) - 1; i >= 0; i--) {
                            QModelIndex childIndex = model()->index(i, 0, index);
                            if (!traverseTree(childIndex, parent, imports, exports, std::nullopt))
                                return false;
                        }
                        return true;
                    }
                }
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
        case QPsdAbstractLayerItem::Adjustment:
            // Slint has no adjustment layers and an adjustment has no
            // element of its own: nothing is emitted, the layer is reported
            reportOmissions(index);
            return true;
        default:
            return true;
        }
        // What Slint cannot draw of the layer is left out and reported
        if (item->type() != QPsdAbstractLayerItem::Folder) {
            drawn.groupClip = maskClip.has_value();
            reportOmissions(index);
        }
        if (!generated)
            return false;

        const bool hasRenderableContent = !element.type.isEmpty()
                                          || !element.children.isEmpty();
        if (!hasRenderableContent)
            return true;
        if (element.type.isEmpty()) {
            if (element.children.isEmpty())
                return true;
            element.type = "Rectangle";
        }
        if (wrapClip)
            wrapInClip(index, *maskClip, &element);

        if (!hint.visible || !item->isVisible())
            element.properties.insert("visible", "false");
        if (!id.isEmpty()) {
            if (hint.interactive) {
                Element touchArea { "TouchArea", element.id, {}, {} };
                outputBase(index, &touchArea, imports);
                if (!hint.visible || !item->isVisible())
                    touchArea.properties.insert("visible", "false");
                element.id = QString();
                if (wrapClip) {
                    // The clipping wrapper keeps the mask's offset in the
                    // TouchArea, which sits at the layer origin
                    outputRect(QRectF(maskClip->rect.topLeft(), QSizeF()), &element, true);
                } else if (item->type() == QPsdAbstractLayerItem::Folder) {
                    element.properties.remove("x");
                    element.properties.remove("y");
                } else {
                    element.properties.insert("x", u"%1.pressed ? 2px : 0px"_s.arg(id));
                    element.properties.insert("y", "self.x");
                }
                touchArea.properties.insert("visible", element.properties.contains("visible") ? element.properties.take("visible") : true);
                touchArea.children.append(element);
                parent->children.append(touchArea);
                exports->append({"callback", id, "clicked", {}});
                if (hint.properties.contains("visible"))
                    exports->append({"bool", id, "visible", touchArea.properties.value("visible", true)});
                if (hint.properties.contains("position")) {
                    exports->append({"length", id, "x", touchArea.properties.value("x")});
                    exports->append({"length", id, "y", touchArea.properties.value("y")});
                }
                if (hint.properties.contains("size")) {
                    if (touchArea.properties.contains("width"))
                        exports->append({"length", id, "width", touchArea.properties.value("width")});
                    if (touchArea.properties.contains("height"))
                        exports->append({"length", id, "height", touchArea.properties.value("height")});
                }
            } else if (element.type == "Text") {
                if (hint.properties.contains("text"))
                    exports->append({"string", id, "text", element.properties.value("text")});
                if (hint.properties.contains("color"))
                    exports->append({"color", id, "color", element.properties.value("color")});
                if (!element.properties.contains("visible"))
                    element.properties.insert("visible", true);
                if (hint.properties.contains("visible"))
                    exports->append({"bool", id, "visible", element.properties.value("visible")});
                parent->children.append(element);
            } else {
                if (!element.properties.contains("visible"))
                    element.properties.insert("visible", true);
                if (hint.properties.contains("visible"))
                    exports->append({"bool", id, "visible", element.properties.value("visible")});
                if (hint.properties.contains("position")) {
                    exports->append({"length", id, "x", element.properties.value("x")});
                    exports->append({"length", id, "y", element.properties.value("y")});
                }
                if (hint.properties.contains("size")) {
                    if (element.properties.contains("width"))
                        exports->append({"length", id, "width", element.properties.value("width")});
                    if (element.properties.contains("height"))
                        exports->append({"length", id, "height", element.properties.value("height")});
                }
                parent->children.append(element);
            }
        } else {
            parent->children.append(element);
        }
        break; }
    case QPsdExporterTreeItemModel::ExportHint::Native: {
        Element element;
        element.id = id;
        outputBase(index, &element, imports);
        converTo(&element, imports, hint);
        if (element.type == "Button"_L1) {
            if (indexMergeMap.contains(index)) {
                const auto &mergedLayers = indexMergeMap.values(index);
                for (const auto &mergedIndex : mergedLayers) {
                    const auto *i = model()->layerItem(mergedIndex);
                    switch (i->type()) {
                    case QPsdAbstractLayerItem::Text: {
                        const auto *textItem = dynamic_cast<const QPsdTextLayerItem *>(i);
                        const auto runs = textItem->runs();
                        QString text;
                        for (const auto &run : runs) {
                            text += run.fontCaps == 2 ? run.text.trimmed().toUpper() : run.text.trimmed();
                        }
                        // Translatable lives on the Native Button itself
                        // (the layer that owns the textSource hint).
                        const bool translatable = hint.properties.contains("translatable"_L1);
                        element.properties.insert("text",
                            translatable
                                ? u"@tr(\"%1\" /* from textSource */)"_s.arg(text)
                                : u"\"%1\""_s.arg(text));
                        break; }
                    case QPsdAbstractLayerItem::Image:
                    case QPsdAbstractLayerItem::Shape: {
                        Element imageElem;
                        imageStore = QPsdImageStore(dir, "images"_L1);
                        const QString name = saveLayerImage(i);
                        imageElem.type = "Image"_L1;
                        imageElem.properties.insert("source", u"@image-url(\"images/%1\")"_s.arg(name));
                        imageElem.properties.insert("image-fit", "contain");
                        element.children.append(imageElem);
                        break; }
                    default:
                        qWarning() << i->type() << "is not supported";
                    }
                }
            }
        }

        if (!hint.visible || !item->isVisible())
            element.properties.insert("visible", "false");
        if (element.type.isEmpty())
            return true;
        if (!id.isEmpty()) {
            if (element.type == "Button" || element.type == "TouchArea") {
                exports->append({"callback", element.id, "clicked", {}});
            } else if (element.type == "Text") {
                if (hint.properties.contains("text"))
                    exports->append({"string", id, "text", element.properties.value("text")});
                if (hint.properties.contains("color"))
                    exports->append({"color", id, "color", element.properties.value("color")});
            } else {
                qWarning() << element.type << "is not supported for" << element.id;
            }
        }

        parent->children.append(element);
        break; }
    case QPsdExporterTreeItemModel::ExportHint::Component: {
        ImportData i;
        ExportData x;
        Element component;
        bool generated = false;
        drawn = {};
        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            // Reported before the children, which reset drawn
            drawn.groupClip = slintFolderClips(item);
            reportOmissions(index);
            generated = outputFolder(index, &component, &i, &x);
            switch (hint.baseElement) {
            case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
                component.type = "";
                break;
            case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
            case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted:
                (*imports)["std-widgets.slint"].insert("Button");
                component.type = "Button";
                component.properties.insert("primary", (hint.baseElement == QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted));
                if (!id.isEmpty())
                    exports->append({"callback", id, "clicked", {}});
                break;
            default:
                break;
            }
            if (!id.isEmpty()) {
                switch (hint.baseElement) {
                case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
                case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted:
                    exports->append({"callback", id, "clicked", {}});
                    break;
                default:
                    break;
                }
                if (hint.properties.contains("visible"))
                    exports->append({"bool", id, "visible", component.properties.value("visible", true)});
            }
            break; }
        case QPsdAbstractLayerItem::Text: {
            generated = outputText(index, &component, &i);
            if (!id.isEmpty() && hint.properties.contains("text"))
                exports->append({"string", id, "text", component.properties.value("text")});
            if (!id.isEmpty() && hint.properties.contains("color"))
                exports->append({"color", id, "color", component.properties.value("color")});
            break; }
        case QPsdAbstractLayerItem::Shape: {
            switch (hint.baseElement) {
            case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
                generated = outputShape(index, &component, &i);
                break;
            case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
            case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted:
                i["std-widgets.slint"].insert("Button");
                generated = outputShape(index, &component, &i, "Button");
                break;
            default:
                return true;
            }

            if (!id.isEmpty()) {
                if (component.type == "Button" || component.type == "TouchArea") {
                    exports->append({"callback", id, "clicked", {}});
                } else if (component.type == "Text") {
                    if (hint.properties.contains("text"))
                        exports->append({"string", id, "text", component.properties.value("text")});
                    if (hint.properties.contains("color"))
                        exports->append({"color", id, "color", component.properties.value("color")});
                } else {
                    qWarning() << component.type << "is not supported for" << id;
                }
            }

            break; }
        case QPsdAbstractLayerItem::Adjustment:
            // As in Embed: nothing is emitted, the layer is reported
            reportOmissions(index);
            return true;
        case QPsdAbstractLayerItem::Image: {
            generated = outputImage(index, &component, &i);
            if (!id.isEmpty()) {
                switch (hint.baseElement) {
                case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
                    if (hint.properties.contains("visible"))
                        exports->append({"bool", id, "visible", component.properties.value("visible", true)});
                    break;
                case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
                case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted:
                    exports->append({"callback", id, "clicked", {}});
                    break;
                default:
                    exports->append({"image", id, "source", component.properties.value("source")});
                    break;
                }
            }
            break; }
        default:
            return true;
        }
        if (item->type() != QPsdAbstractLayerItem::Folder)
            reportOmissions(index);
        if (!generated)
            return false;
        if (!saveTo(hint.componentName, &component, i, x))
            return false;

        for (auto v = x.cbegin(), end = x.cend(); v != end; ++v) {
            const auto entry = *v;
            exports->append({entry.type, id, u"%1-%2"_s.arg(entry.id, entry.name), entry.value});
        }

        (*imports)[hint.componentName + ".slint"].insert(hint.componentName);
        Element element;
        element.type = hint.componentName;
        element.id = id;
        outputBase(index, &element, imports);
        if (!hint.visible || !item->isVisible())
            element.properties.insert("visible", "false");
        parent->children.append(element);
        break; }
    case QPsdExporterTreeItemModel::ExportHint::Merged:
    case QPsdExporterTreeItemModel::ExportHint::Skip:
        return true;
    }
    return true;
};

bool QPsdExporterSlintPlugin::outputText(const QModelIndex &textIndex, Element *element, ImportData *imports) const
{
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    if (!text) {
        qWarning() << "Invalid text layer item for index" << textIndex;
        return false;
    }
    // Warped, transformed or list text and run features a Slint Text cannot
    // draw stay a native Text: the attributes are left out and reported
    reportTextOmissions(text);

    const bool translatable = model()->layerHint(textIndex).properties.contains("translatable"_L1);
    auto formatText = [translatable](const QString &literal) {
        return translatable ? u"@tr(\"%1\")"_s.arg(literal) : u"\"%1\""_s.arg(literal);
    };
    // A rotated text box: the element (a Text, or the Rectangle holding the
    // shadow or the runs) is the unrotated box, turned about its top-left
    // corner. Its position is relative to the parent element, as in
    // computeBaseRect().
    const auto rotation = slintTextRotation(text);
    const auto applyRotation = [&]() {
        if (!rotation)
            return;
        QPointF topLeft = rotation->topLeft;
        if (textIndex.parent().isValid()) {
            if (const auto *parentItem = model()->layerItem(textIndex.parent()))
                topLeft -= parentItem->rect().topLeft();
        }
        outputRect(QRectF(topLeft, rotation->size), element);
        element->properties.insert("transform-rotation",
                                   u"%1deg"_s.arg(QString::number(rotation->angle, 'f', 2)));
        element->properties.insert("transform-origin", u"{ x: 0px, y: 0px }"_s);
    };
    const auto shadow = parseDropShadow(text->dropShadow());
    const auto runs = text->runs();
    if (runs.isEmpty()) {
        element->type = "Text";
        if (!outputBase(textIndex, element, imports, text->bounds().toRect()))
            return false;
        element->properties.insert("text", formatText(QString()));
        element->properties.insert("color", "#000000");
        applyRotation();
        return true;
    }
    // One run: a shadow Text, offset but not blurred or spread. Several
    // runs: a stroke is drawn instead, which is no drop shadow, so the
    // effect counts as left out (reportOmissions)
    drawn.dropShadow = shadow.has_value() && runs.size() == 1;
    if (drawn.dropShadow) {
        if (shadow->blur > 0)
            reportUnsupported(text, u"drop shadow blur"_s);
        if (shadow->spread > 0.001)
            reportUnsupported(text, u"drop shadow spread"_s);
    }
    if (runs.size() == 1) {
        const auto run = runs.first();
        QRect rect = computeTextBounds(text);
        QString displayText = run.text.trimmed();
        if (run.fontCaps == 2)
            displayText = displayText.toUpper();
        displayText.replace("\n"_L1, "\\n"_L1);

        auto setTextProperties = [&](Element *e) {
            e->type = "Text";
            e->properties.insert("text", formatText(displayText));
            e->properties.insert("font-family", u"\"%1\""_s.arg(run.font.family()));
            e->properties.insert("font-size", u"%1px"_s.ARGF(run.font.pointSizeF() * fontScaleFactor));
            if (const int w = slintFontWeight(run); w > 0)
                e->properties.insert("font-weight", w);
            if (run.font.italic() || run.fauxItalic)
                e->properties.insert("font-italic", true);
            if (run.font.letterSpacingType() == QFont::AbsoluteSpacing) {
                const qreal ls = run.font.letterSpacing();
                if (qAbs(ls) > 0.01)
                    e->properties.insert("letter-spacing", u"%1px"_s.ARGF(ls * fontScaleFactor));
            } else if (run.font.letterSpacingType() == QFont::PercentageSpacing) {
                const qreal ls = run.font.letterSpacing();
                if (ls > 0.01 && qAbs(ls - 100.0) > 0.01)
                    e->properties.insert("letter-spacing", u"%1px"_s.ARGF((ls - 100.0) / 100.0 * run.font.pointSizeF() * fontScaleFactor));
            }
            e->properties.insert("horizontal-alignment",
                horizontalAlignmentString(run.alignment, {"left"_L1, "right"_L1, "center"_L1, "left"_L1}));
            {
                const auto vAlign = verticalAlignmentString(run.alignment, {"top"_L1, "bottom"_L1, "center"_L1});
                if (!vAlign.isEmpty())
                    e->properties.insert("vertical-alignment", vAlign);
            }
            if (text->textType() == QPsdTextLayerItem::TextType::ParagraphText) {
                e->properties.insert("overflow", "clip");
                e->properties.insert("wrap", "word-wrap");
            }
        };

        if (shadow) {
            element->type = "Rectangle";
            if (!outputBase(textIndex, element, imports, rect))
                return false;
            element->properties.insert("background", "transparent");

            Element shadowText;
            setTextProperties(&shadowText);
            shadowText.properties.insert("color", colorToSlint(shadow->color));
            const auto offset = dropShadowOffset(*shadow, true);
            shadowText.properties.insert("x", u"%1px"_s.ARGF(offset.x()));
            shadowText.properties.insert("y", u"%1px"_s.ARGF(offset.y()));
            shadowText.properties.insert("width", "100%");
            shadowText.properties.insert("height", "100%");
            element->children.append(shadowText);

            Element mainText;
            setTextProperties(&mainText);
            mainText.properties.insert("color", colorToSlint(run.color));
            mainText.properties.insert("width", "100%");
            mainText.properties.insert("height", "100%");
            element->children.append(mainText);
        } else {
            setTextProperties(element);
            if (!outputBase(textIndex, element, imports, rect))
                return false;
            element->properties.insert("color", colorToSlint(run.color));
        }
    } else {
        element->type = "Rectangle";
        if (text->textType() == QPsdTextLayerItem::TextType::ParagraphText)
            element->properties.insert("clip", true);
        QRect multiRect = computeTextBounds(text);
        if (!outputBase(textIndex, element, imports, multiRect))
            return false;

        Element verticalLayout;
        verticalLayout.type = "VerticalLayout";
        verticalLayout.properties.insert("padding", 0);

        Element horizontalLayout;
        horizontalLayout.type = "HorizontalLayout";
        horizontalLayout.properties.insert("padding", 0);
        horizontalLayout.properties.insert("spacing", 0);

        for (const auto &run : runs) {
            const auto texts = run.text.trimmed().split("\n");
            bool first = true;
            for (const auto &text : texts) {
                if (first) {
                    first = false;
                } else {
                    verticalLayout.children.append(horizontalLayout);
                    horizontalLayout.children.clear();
                }
                Element textElement;
                textElement.type = "Text";
                QString displayText = text;
                if (run.fontCaps == 2)
                    displayText = displayText.toUpper();
                textElement.properties.insert("text", formatText(displayText));
                textElement.properties.insert("font-family", u"\"%1\""_s.arg(run.font.family()));
                textElement.properties.insert("font-size", u"%1px"_s.ARGF(run.font.pointSizeF() * fontScaleFactor));
                if (const int w = slintFontWeight(run); w > 0)
                    textElement.properties.insert("font-weight", w);
                if (run.font.italic() || run.fauxItalic)
                    textElement.properties.insert("font-italic", true);
                if (run.font.letterSpacingType() == QFont::AbsoluteSpacing) {
                    const qreal ls = run.font.letterSpacing();
                    if (qAbs(ls) > 0.01)
                        textElement.properties.insert("letter-spacing", u"%1px"_s.ARGF(ls * fontScaleFactor));
                } else if (run.font.letterSpacingType() == QFont::PercentageSpacing) {
                    const qreal ls = run.font.letterSpacing();
                    if (ls > 0.01 && qAbs(ls - 100.0) > 0.01)
                        textElement.properties.insert("letter-spacing", u"%1px"_s.ARGF((ls - 100.0) / 100.0 * run.font.pointSizeF() * fontScaleFactor));
                }
                textElement.properties.insert("color", colorToSlint(run.color));
                textElement.properties.insert("horizontal-alignment",
                    horizontalAlignmentString(run.alignment, {"left"_L1, "right"_L1, "center"_L1, "left"_L1}));
                {
                    const auto vAlign = verticalAlignmentString(run.alignment, {"top"_L1, "bottom"_L1, "center"_L1});
                    if (!vAlign.isEmpty())
                        textElement.properties.insert("vertical-alignment", vAlign);
                }
                if (shadow) {
                    // slint doesn't support dropshadow for text
                    textElement.properties.insert("stroke-width", slintLength(2 * unitScale));
                    textElement.properties.insert("stroke", shadow->color.name(QColor::HexArgb));
                }
                horizontalLayout.children.append(textElement);
            }
        }
        verticalLayout.children.append(horizontalLayout);
        element->children.append(verticalLayout);
    }
    applyRotation();
    return true;
};

bool QPsdExporterSlintPlugin::outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports, const QString &base) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    const auto path = shape->pathInfo();

    // Slint has no texture brush, no gradient beyond linear/radial/conical,
    // no gradient on an ellipse, no gradient or pattern stroke and no mask on
    // a vector element: the shape stays native, those attributes are left out
    // and reported
    reportShapeOmissions(shape);

    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: {
        // Ellipse detection: if radius >= half the smaller dimension and non-square,
        // Rectangle+border-radius produces a stadium shape. Use Path+CubicTo instead.
        {
            const qreal minDim = qMin(path.rect.width(), path.rect.height());
            if (path.radius * 2 >= minDim && path.rect.width() != path.rect.height()
                && path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle) {
                element->type = "Path";
                if (!outputBase(shapeIndex, element, imports))
                    return false;
                const qreal cx = path.rect.center().x() * horizontalScale;
                const qreal cy = path.rect.center().y() * verticalScale;
                const qreal rx = path.rect.width() * horizontalScale / 2.0;
                const qreal ry = path.rect.height() * verticalScale / 2.0;
                if (shape->brush().style() == Qt::SolidPattern)
                    element->properties.insert("fill", colorToSlint(shape->brush().color()));
                if (!slintPlainPen(shape->pen())) {
                    element->properties.insert("stroke", "transparent");
                } else {
                    element->properties.insert("stroke", colorToSlint(shape->pen().color()));
                    element->properties.insert("stroke-width",
                        slintLength(slintStrokeWidth(shape->pen(), unitScale, true)));
                }
                // Approximate ellipse with 4 cubic bezier curves
                constexpr qreal k = 0.5522847498;
                auto fmt = [](qreal v) { return QString::number(v, 'f', 2); };
                auto addMoveTo = [&](qreal x, qreal y) {
                    Element cmd; cmd.type = "MoveTo";
                    cmd.properties.insert("x", fmt(x));
                    cmd.properties.insert("y", fmt(y));
                    element->children.append(cmd);
                };
                auto addCubicTo = [&](qreal c1x, qreal c1y, qreal c2x, qreal c2y, qreal x, qreal y) {
                    Element cmd; cmd.type = "CubicTo";
                    cmd.properties.insert("control-1-x", fmt(c1x));
                    cmd.properties.insert("control-1-y", fmt(c1y));
                    cmd.properties.insert("control-2-x", fmt(c2x));
                    cmd.properties.insert("control-2-y", fmt(c2y));
                    cmd.properties.insert("x", fmt(x));
                    cmd.properties.insert("y", fmt(y));
                    element->children.append(cmd);
                };
                addMoveTo(cx, cy - ry);
                addCubicTo(cx + rx * k, cy - ry, cx + rx, cy - ry * k, cx + rx, cy);
                addCubicTo(cx + rx, cy + ry * k, cx + rx * k, cy + ry, cx, cy + ry);
                addCubicTo(cx - rx * k, cy + ry, cx - rx, cy + ry * k, cx - rx, cy);
                addCubicTo(cx - rx, cy - ry * k, cx - rx * k, cy - ry, cx, cy - ry);
                return true;
            }
        }
        bool filled = isFilledRect(path, shape);
        if (!filled || base != "Rectangle") {
            element->type = base;
            if (!outputBase(shapeIndex, element, imports))
                return false;
        }

        Element element2;
        element2.type = "Rectangle";
        if (filled) {
            if (!outputBase(shapeIndex, &element2, imports))
                return false;
        } else {
            outputRect(path.rect, &element2);
        }
        const auto shapeShadow = parseDropShadow(shape->dropShadow());
        if (shapeShadow) {
            drawn.dropShadow = true;
            if (shapeShadow->spread > 0.001)
                reportUnsupported(shape, u"drop shadow spread"_s);
            element2.properties.insert("drop-shadow-color", shapeShadow->color.name(QColor::HexArgb));
            const auto offset = dropShadowOffset(*shapeShadow, true);
            element2.properties.insert("drop-shadow-offset-x", u"%1px"_s.ARGF(offset.x()));
            element2.properties.insert("drop-shadow-offset-y", u"%1px"_s.ARGF(offset.y()));
            element2.properties.insert("drop-shadow-blur", u"%1px"_s.ARGF(shapeShadow->blur));
        }

        if (!shape->gradient()) {
            if (slintPlainPen(shape->pen())) {
                const qreal dw = slintStrokeWidth(shape->pen(), unitScale, true);
                outputRect(adjustRectForStroke(path.rect, shape->strokeAlignment(), dw), &element2);
                element2.properties.insert("border-width", slintLength(dw));
                element2.properties.insert("border-color", shape->pen().color().name());
            }
        }
        const auto *g = effectiveGradient(shape);
        if (g) {
            switch (g->type()) {
            case QGradient::LinearGradient: {
                const auto linear = reinterpret_cast<const QLinearGradient *>(g);
                const auto angle = std::atan2(linear->finalStop().x() - linear->start().x(), linear->finalStop().y() - linear->start().y());
                QStringList grad = { "@linear-gradient(" + QString::number(180.0 - angle * 180.0 / M_PI, 'f', 3) + "deg" };
                for (const auto &stop : linear->stops()) {
                    grad.append(colorToSlint(stop.second) + " " + QString::number(stop.first * 100) + "%");
                }
                const QString gradString = grad.join(", ") + ")";
                element2.properties.insert("background", gradString);
                break; }
            case QGradient::RadialGradient: {
                const auto radial = reinterpret_cast<const QRadialGradient *>(g);
                const qreal radius = radial->radius();
                const QPointF center = radial->center();
                // Slint @radial-gradient(circle) uses CSS farthest-corner sizing
                // Scale stop positions: Qt radius vs CSS farthest-corner distance
                const qreal farthestCorner = std::sqrt(center.x() * center.x() + center.y() * center.y());
                const qreal scale = (farthestCorner > 0) ? (radius / farthestCorner) : 1.0;
                QStringList grad = { "@radial-gradient(circle" };
                const auto stops = radial->stops();
                for (const auto &stop : stops) {
                    grad.append(colorToSlint(stop.second) + " " + QString::number(stop.first * scale * 100) + "%");
                }
                if (!stops.isEmpty() && scale < 1.0) {
                    grad.append(colorToSlint(stops.last().second) + " 100%");
                }
                const QString gradString = grad.join(", ") + ")";
                element2.properties.insert("background", gradString);
                break; }
            case QGradient::ConicalGradient: {
                const auto conical = reinterpret_cast<const QConicalGradient *>(g);
                QStringList grad = { "@conic-gradient(from " +
                    QString::number(std::fmod(90.0 - conical->angle() + 360.0, 360.0), 'f', 3) + "deg" };
                const auto qtStops = conical->stops();
                for (int i = qtStops.size() - 1; i >= 0; --i) {
                    grad.append(colorToSlint(qtStops.at(i).second) + " " +
                        QString::number((1.0 - qtStops.at(i).first) * 360) + "deg");
                }
                const QString gradString = grad.join(", ") + ")";
                element2.properties.insert("background", gradString);
                break; }
            default:
                break;
            }
        } else {
            if (shape->brush().style() == Qt::SolidPattern)
                element2.properties.insert("background", shape->brush().color().name());
        }
        if (path.radius > 0)
            element2.properties.insert("border-radius", slintLength(path.radius * horizontalScale));
        if (!filled || base != "Rectangle") {
            element->children.append(element2);
        } else {
            *element = element2;
        }
        break; }
    case QPsdAbstractLayerItem::PathInfo::Path: {
        element->type = "Path";
        if (!outputBase(shapeIndex, element, imports))
            return false;
        const auto *pathGrad = effectiveGradient(shape);
        if (pathGrad) {
            element->properties.insert("stroke", "transparent");
            switch (pathGrad->type()) {
            case QGradient::LinearGradient: {
                const auto linear = reinterpret_cast<const QLinearGradient *>(pathGrad);
                const auto angle = std::atan2(linear->finalStop().x() - linear->start().x(), linear->finalStop().y() - linear->start().y());
                QStringList grad { "@linear-gradient(" + QString::number(180.0 - angle * 180.0 / M_PI, 'f', 3) + "deg " };
                for (const auto &stop : linear->stops()) {
                    grad.append(colorToSlint(stop.second) + " " + QString::number(stop.first * 100) + "%");
                }
                const QString gradString = grad.join(", ") + ")";
                element->properties.insert("fill", gradString);
                break; }
            case QGradient::RadialGradient: {
                const auto radial = reinterpret_cast<const QRadialGradient *>(pathGrad);
                const qreal radius = radial->radius();
                const QPointF center = radial->center();
                const qreal farthestCorner = std::sqrt(center.x() * center.x() + center.y() * center.y());
                const qreal scale = (farthestCorner > 0) ? (radius / farthestCorner) : 1.0;
                QStringList grad = { "@radial-gradient(circle" };
                const auto stops = radial->stops();
                for (const auto &stop : stops) {
                    grad.append(colorToSlint(stop.second) + " " + QString::number(stop.first * scale * 100) + "%");
                }
                if (!stops.isEmpty() && scale < 1.0) {
                    grad.append(colorToSlint(stops.last().second) + " 100%");
                }
                const QString gradString = grad.join(", ") + ")";
                element->properties.insert("fill", gradString);
                break; }
            case QGradient::ConicalGradient: {
                const auto conical = reinterpret_cast<const QConicalGradient *>(pathGrad);
                QStringList grad = { "@conic-gradient(from " +
                    QString::number(std::fmod(90.0 - conical->angle() + 360.0, 360.0), 'f', 3) + "deg" };
                const auto qtStops = conical->stops();
                for (int i = qtStops.size() - 1; i >= 0; --i) {
                    grad.append(colorToSlint(qtStops.at(i).second) + " " +
                        QString::number((1.0 - qtStops.at(i).first) * 360) + "deg");
                }
                const QString gradString = grad.join(", ") + ")";
                element->properties.insert("fill", gradString);
                break; }
            default:
                break;
            }
        } else {
            const QPen pen = shape->pen();
            element->properties.insert("stroke-width", slintLength(slintStrokeWidth(pen, unitScale, false)));
            if (!slintPlainPen(pen)) {
                element->properties.insert("stroke", "transparent");
            } else {
                element->properties.insert("stroke", pen.color().name());
                // Path caps and joins are native; Slint's defaults (butt,
                // miter) are left implicit so that such output is unchanged
                if (pen.capStyle() == Qt::RoundCap)
                    element->properties.insert("stroke-line-cap", "round");
                else if (pen.capStyle() == Qt::SquareCap)
                    element->properties.insert("stroke-line-cap", "square");
                if (pen.joinStyle() == Qt::RoundJoin)
                    element->properties.insert("stroke-line-join", "round");
                else if (pen.joinStyle() == Qt::BevelJoin)
                    element->properties.insert("stroke-line-join", "bevel");
            }
            // A texture brush (diamond gradient) or a pattern fill is left out
            if (shape->brush().style() == Qt::SolidPattern)
                element->properties.insert("fill", shape->brush().color().name());
            else
                element->properties.insert("fill", "transparent");
        }
        if (!outputPath(path.path, element))
            return false;
        {
            // Without a viewbox Slint stretches the bounding box of the
            // commands over the element. A path that does not fill its layer
            // rect (an arc of an ellipse, a sector) gets a viewbox of the
            // element's own size, so that the commands are drawn in element
            // coordinates. Paths that fill their rect up to the margin a PSD
            // layer rect (pixel bounds) leaves for anti-aliasing and the
            // stroke keep their output: up to 10% of the side (at least
            // 1.5px) plus the pen width on each edge. (psd-zoo
            // shape/ellipse_tall and ellipse_wide, 1px margins, score 100.00%
            // stretched against the merged composite, 99.93% and 99.99% with
            // a viewbox; the regression data simple/path_with_border has 11px
            // of a 153px side for a 17px stroke.)
            const QRect base = computeBaseRect(shapeIndex);
            const int w = qRound(base.width() * horizontalScale);
            const int h = qRound(base.height() * verticalScale);
            if (w > 0 && h > 0) {
                QPainterPath emitted; // the commands as written (slintPathNumber)
                const auto w3 = [](qreal v) { return slintPathNumber(v).toDouble(); };
                for (const auto &cmd : pathToCommands(path.path, horizontalScale, verticalScale)) {
                    switch (cmd.type) {
                    case PathCommand::MoveTo:
                        emitted.moveTo(w3(cmd.x), w3(cmd.y));
                        break;
                    case PathCommand::LineTo:
                        emitted.lineTo(w3(cmd.x), w3(cmd.y));
                        break;
                    case PathCommand::CubicTo:
                        emitted.cubicTo(w3(cmd.c1x), w3(cmd.c1y), w3(cmd.c2x),
                                        w3(cmd.c2y), w3(cmd.x), w3(cmd.y));
                        break;
                    case PathCommand::Close:
                        break;
                    }
                }
                const QRectF box(0, 0, w, h);
                const qreal pen = slintPlainPen(shape->pen()) ? shape->pen().widthF() * unitScale : 0;
                const qreal mx = qMax<qreal>(1.5, 0.1 * w) + pen;
                const qreal my = qMax<qreal>(1.5, 0.1 * h) + pen;
                const auto fills = [&](const QRectF &r) {
                    return qAbs(r.left() - box.left()) <= mx && qAbs(r.top() - box.top()) <= my
                        && qAbs(r.right() - box.right()) <= mx
                        && qAbs(r.bottom() - box.bottom()) <= my;
                };
                if (!emitted.isEmpty()
                    && !(fills(emitted.boundingRect()) && fills(emitted.controlPointRect()))) {
                    element->properties.insert("viewbox-x", 0);
                    element->properties.insert("viewbox-y", 0);
                    element->properties.insert("viewbox-width", w);
                    element->properties.insert("viewbox-height", h);
                }
            }
        }
        break; }
    case QPsdAbstractLayerItem::PathInfo::None: {
        element->type = base;
        if (!outputBase(shapeIndex, element, imports))
            return false;
        Element element2;
        element2.type = "Rectangle";
        if (!outputBase(shapeIndex, &element2, imports))
            return false;
        const auto *g = effectiveGradient(shape);
        if (g) {
            switch (g->type()) {
            case QGradient::LinearGradient: {
                const auto linear = reinterpret_cast<const QLinearGradient *>(g);
                const auto angle = std::atan2(linear->finalStop().x() - linear->start().x(), linear->finalStop().y() - linear->start().y());
                QStringList grad = { "@linear-gradient(" + QString::number(180.0 - angle * 180.0 / M_PI, 'f', 3) + "deg" };
                for (const auto &stop : linear->stops()) {
                    grad.append(colorToSlint(stop.second) + " " + QString::number(stop.first * 100) + "%");
                }
                const QString gradString = grad.join(", ") + ")";
                element2.properties.insert("background", gradString);
                break; }
            case QGradient::RadialGradient: {
                const auto radial = reinterpret_cast<const QRadialGradient *>(g);
                const qreal radius = radial->radius();
                const QPointF center = radial->center();
                const qreal farthestCorner = std::sqrt(center.x() * center.x() + center.y() * center.y());
                const qreal scale = (farthestCorner > 0) ? (radius / farthestCorner) : 1.0;
                QStringList grad = { "@radial-gradient(circle" };
                const auto stops = radial->stops();
                for (const auto &stop : stops) {
                    grad.append(colorToSlint(stop.second) + " " + QString::number(stop.first * scale * 100) + "%");
                }
                if (!stops.isEmpty() && scale < 1.0) {
                    grad.append(colorToSlint(stops.last().second) + " 100%");
                }
                const QString gradString = grad.join(", ") + ")";
                element2.properties.insert("background", gradString);
                break; }
            case QGradient::ConicalGradient: {
                const auto conical = reinterpret_cast<const QConicalGradient *>(g);
                QStringList grad = { "@conic-gradient(from " +
                    QString::number(std::fmod(90.0 - conical->angle() + 360.0, 360.0), 'f', 3) + "deg" };
                const auto qtStops = conical->stops();
                for (int i = qtStops.size() - 1; i >= 0; --i) {
                    grad.append(colorToSlint(qtStops.at(i).second) + " " +
                        QString::number((1.0 - qtStops.at(i).first) * 360) + "deg");
                }
                const QString gradString = grad.join(", ") + ")";
                element2.properties.insert("background", gradString);
                break; }
            default:
                break;
            }
        } else if (shape->brush().style() == Qt::SolidPattern) {
            element2.properties.insert("background", shape->brush().color().name());
        }
        // No gradient and no solid colour (a pattern fill, a diamond
        // gradient or no fill at all): the rectangle stays without a fill
        element->children.append(element2);
        break; }
    default:
        break;
    }
    return true;
};

bool QPsdExporterSlintPlugin::outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const
{
    const auto *image = dynamic_cast<const QPsdImageLayerItem *>(model()->layerItem(imageIndex));
    imageStore = QPsdImageStore(dir, "images"_L1);
    QString name = saveLayerImage(image);
    if (name.isEmpty())
        return true;

    // saveLayerImage paints none of the effects Slint cannot draw; they are
    // reported by reportOmissions
    element->type = "Image";
    if (!outputBase(imageIndex, element, imports))
        return false;
    element->properties.insert("source", u"@image-url(\"images/%1\")"_s.arg(name));
    // The scale mode only exists on Figma-made items; PSD-made ones keep contain
    switch (image->imageFit()) {
    case QPsdImageLayerItem::Fill:
        element->properties.insert("image-fit", "cover");
        break;
    case QPsdImageLayerItem::Tile:
        // Native tiling; Slint draws the tiles at the image's own size
        element->properties.insert("horizontal-tiling", "repeat");
        element->properties.insert("vertical-tiling", "repeat");
        if (image->tileScale() > 0 && !qFuzzyCompare(image->tileScale(), 1.0))
            reportUnsupported(image, u"image fill tile scale"_s);
        break;
    case QPsdImageLayerItem::Stretch:
        element->properties.insert("image-fit", "fill");
        if (image->hasImageTransform() && !image->imageTransform().isIdentity())
            reportUnsupported(image, u"image fill transform"_s);
        break;
    case QPsdImageLayerItem::Fit:
    case QPsdImageLayerItem::Unspecified:
    default:
        element->properties.insert("image-fit", "contain");
        break;
    }

    const auto *border = image->border();
    if (border && border->isEnable()) {
        drawn.stroke = true;
        // The border is a solid colour at full opacity, blended normally
        if (border->fillType() == QPsdBorder::Gradient)
            reportUnsupported(image, u"gradient stroke effect"_s);
        else if (border->fillType() == QPsdBorder::Pattern)
            reportUnsupported(image, u"pattern stroke effect"_s);
        if (border->opacity() < 1.0)
            reportUnsupported(image, u"stroke effect opacity"_s);
        if (!slintIsPlainBlend(border->blendMode()))
            reportUnsupported(image, u"stroke effect blend mode %1"_s.arg(slintBlendName(border->blendMode())));
        const qreal bw = border->size() * unitScale;
        Element wrapper;
        wrapper.type = "Rectangle";
        if (!outputBase(imageIndex, &wrapper, imports))
            return false;
        QRect baseRect = computeBaseRect(imageIndex);
        switch (border->position()) {
        case QPsdBorder::Outer:
            // Expand wrapper outward; image stays at border offset inside
            wrapper.properties.insert("x", slintLength((baseRect.x() - border->size()) * horizontalScale));
            wrapper.properties.insert("y", slintLength((baseRect.y() - border->size()) * verticalScale));
            wrapper.properties.insert("width", slintLength((baseRect.width() + 2 * border->size()) * horizontalScale));
            wrapper.properties.insert("height", slintLength((baseRect.height() + 2 * border->size()) * verticalScale));
            element->properties.insert("x", slintLength(bw));
            element->properties.insert("y", slintLength(bw));
            break;
        case QPsdBorder::Inner:
            // Keep wrapper at original size; image shrinks inside the border
            element->properties.insert("x", slintLength(bw));
            element->properties.insert("y", slintLength(bw));
            element->properties.insert("width", slintLength((baseRect.width() - 2 * border->size()) * horizontalScale));
            element->properties.insert("height", slintLength((baseRect.height() - 2 * border->size()) * verticalScale));
            break;
        case QPsdBorder::Center:
            // Expand wrapper by half stroke; image offset by half stroke
            wrapper.properties.insert("x", slintLength((baseRect.x() - border->size() / 2.0) * horizontalScale));
            wrapper.properties.insert("y", slintLength((baseRect.y() - border->size() / 2.0) * verticalScale));
            wrapper.properties.insert("width", slintLength((baseRect.width() + border->size()) * horizontalScale));
            wrapper.properties.insert("height", slintLength((baseRect.height() + border->size()) * verticalScale));
            element->properties.insert("x", slintLength(bw / 2.0));
            element->properties.insert("y", slintLength(bw / 2.0));
            break;
        }
        wrapper.properties.insert("border-width", slintLength(bw));
        wrapper.properties.insert("border-color", border->color().name());
        wrapper.properties.insert("background", "transparent");
        wrapper.children.append(*element);
        *element = wrapper;
    }

    return true;
};

// Reports what Slint cannot draw of a layer: an adjustment layer as a whole,
// a blend mode, a clipping mask, masks and the layer effects the output
// functions did not draw (drawn). The layer's element is kept as it is.
void QPsdExporterSlintPlugin::reportOmissions(const QModelIndex &index) const
{
    const auto *item = model()->layerItem(index);
    if (!item)
        return;
    const auto type = item->type();
    if (type == QPsdAbstractLayerItem::Adjustment) {
        const auto *adjustment = static_cast<const QPsdAdjustmentLayerItem *>(item);
        reportUnsupported(item, u"adjustment layer %1"_s.arg(slintAdjustmentName(adjustment->adjustmentKey())));
        return;
    }

    const auto blendMode = item->record().blendMode();
    if (!slintIsPlainBlend(blendMode)) {
        reportUnsupported(item, (type == QPsdAbstractLayerItem::Folder ? u"group blend mode %1"_s
                                                                       : u"blend mode %1"_s)
                                    .arg(slintBlendName(blendMode)));
    }

    // A clipped layer needs a base layer below it in the same group
    if (item->record().clipping() == QPsdLayerRecord::NonBase
        && index.row() + 1 < model()->rowCount(index.parent())) {
        reportUnsupported(item, u"clipping mask"_s);
    }

    // Layer masks are applied to the images of image layers; vector
    // elements, texts and groups have none
    if (!item->layerMask().isNull() && type != QPsdAbstractLayerItem::Image)
        reportUnsupported(item, u"layer mask"_s);
    // A shape's vector mask is its geometry (reportShapeOmissions); other
    // layers are clipped by (rounded) rectangular masks only (slintMaskClip),
    // with a hard edge at full density
    if (type != QPsdAbstractLayerItem::Shape
        && item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None) {
        if (!drawn.groupClip) {
            reportUnsupported(item, u"vector mask"_s);
        } else {
            if (item->vectorMaskDensity() < 255)
                reportUnsupported(item, u"vector mask density"_s);
            if (item->vectorMaskFeather() > 0)
                reportUnsupported(item, u"vector mask feather"_s);
        }
    }

    const auto effects = slintLayerEffects(item);
    for (const SlintEffect effect : effects) {
        bool isDrawn = false;
        switch (effect) {
        // Inner glow, satin and gradient overlay are no longer painted
        // into the layer image by saveLayerImage: always reported
        case SlintEffect::DropShadow:
            isDrawn = drawn.dropShadow;
            break;
        case SlintEffect::Stroke:
            isDrawn = drawn.stroke && item->borders().size() <= 1;
            break;
        default:
            break;
        }
        if (!isDrawn)
            reportUnsupported(item, slintEffectName(effect));
    }
    if (item->layerBlur() > 0)
        reportUnsupported(item, u"layer blur"_s);

    // With effects, outputBase() uses the layer opacity only; image layers
    // get the fill opacity in their pixels (saveLayerImage)
    if ((type == QPsdAbstractLayerItem::Shape || type == QPsdAbstractLayerItem::Text)
        && computeEffectiveOpacity(item).hasEffects && item->fillOpacity() < 1.0) {
        reportUnsupported(item, u"fill opacity"_s);
    }
}

// Reports what a Slint Text cannot draw of a text layer. Faux bold and faux
// italic are drawn as a bold weight and an italic style, so they are not
// reported.
void QPsdExporterSlintPlugin::reportTextOmissions(const QPsdTextLayerItem *text) const
{
    QStringList omitted;
    const auto omit = [&omitted](const QString &attribute) {
        if (!omitted.contains(attribute))
            omitted.append(attribute);
    };
    if (text->isWarped())
        omit(u"text warp"_s);
    if (!text->textPath().isEmpty())
        omit(u"text on path"_s);
    if (text->orientation() == Qt::Vertical)
        omit(u"vertical text"_s);
    {
        const auto aa = text->antiAliasMethod();
        if (aa == QPsdTextLayerItem::AntiAliasMethod::None)
            omit(u"anti-aliasing None"_s);
        else if (aa == QPsdTextLayerItem::AntiAliasMethod::Strong)
            omit(u"anti-aliasing Strong"_s);
    }
    {
        // A uniform scale is folded into the font size
        const QTransform t = text->transform();
        // and a rotation of a text box in text space into transform-rotation
        if ((qAbs(t.m12()) > 0.001 || qAbs(t.m21()) > 0.001
             || qAbs(t.m11() - t.m22()) > 0.001 * qMax(qAbs(t.m11()), qAbs(t.m22())))
            && !slintTextRotation(text))
            omit(u"text transform"_s);
    }
    const auto isEmoji = [](char32_t c) {
        return (c >= 0x1F000 && c <= 0x1FAFF) || (c >= 0x2600 && c <= 0x27BF);
    };
    const auto runs = text->runs();
    QString fullText;
    for (const auto &run : runs)
        fullText += run.text;
    const bool multiLine = fullText.trimmed().contains(u'\n');
    for (const auto &run : runs) {
        if (run.fontCaps == 1)
            omit(u"small caps"_s);
        // A Slint Text has no text decoration, line height, justification,
        // paragraph indents or paragraph spacing
        if (run.underline)
            omit(u"underline"_s);
        if (run.strikethrough)
            omit(u"strikethrough"_s);
        if (multiLine && run.lineHeight > 0)
            omit(u"leading"_s);
        if ((run.alignment & Qt::AlignHorizontal_Mask) == Qt::AlignJustify)
            omit(u"text justification"_s);
        if (qAbs(run.firstLineIndent) > 0.001 || qAbs(run.startIndent) > 0.001
            || qAbs(run.endIndent) > 0.001)
            omit(u"paragraph indent"_s);
        if (multiLine && (qAbs(run.spaceBefore) > 0.001 || qAbs(run.spaceAfter) > 0.001))
            omit(u"paragraph spacing"_s);
        if (qAbs(run.horizontalScale - 1.0) > 0.001 || qAbs(run.verticalScale - 1.0) > 0.001)
            omit(u"glyph scale"_s);
        if (qAbs(run.baselineShift) > 0.001)
            omit(u"baseline shift"_s);
        // Slint Text draws neither the bullet / number markers nor their indent
        if (run.listLevel >= 0)
            omit(u"list marker"_s);
        for (const char32_t c : run.text.toUcs4()) {
            if (isEmoji(c)) {
                omit(u"color emoji glyphs"_s);
                break;
            }
        }
    }
    for (const QString &attribute : std::as_const(omitted))
        reportUnsupported(text, attribute);
}

// Reports the fill, stroke and mask attributes of a shape layer that
// outputShape() leaves out
void QPsdExporterSlintPlugin::reportShapeOmissions(const QPsdShapeLayerItem *shape) const
{
    const auto path = shape->pathInfo();
    // outputShape() draws a non-square rounded rectangle with a full radius
    // as an elliptic Path with a solid fill only
    const bool ellipse = path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle
        && path.radius * 2 >= qMin(path.rect.width(), path.rect.height())
        && path.rect.width() != path.rect.height();
    const auto gradientName = [](const QGradient *g) {
        switch (g->type()) {
        case QGradient::LinearGradient: return u"linear gradient fill"_s;
        case QGradient::RadialGradient: return u"radial gradient fill"_s;
        case QGradient::ConicalGradient: return u"angle gradient fill"_s;
        default: break;
        }
        return u"gradient fill"_s;
    };

    const QGradient *g = effectiveGradient(shape);
    if (g) {
        const bool supported = g->type() == QGradient::LinearGradient
            || g->type() == QGradient::RadialGradient
            || g->type() == QGradient::ConicalGradient;
        if (!supported || ellipse)
            reportUnsupported(shape, gradientName(g));
    } else if (shape->brush().style() == Qt::TexturePattern) {
        // Only the diamond gradient is sampled into a texture brush
        reportUnsupported(shape, u"diamond gradient fill"_s);
    } else if (shape->brush().style() == Qt::NoBrush && !shape->vscgPatternId().isEmpty()) {
        reportUnsupported(shape, u"pattern fill"_s);
    }

    const QPen pen = shape->pen();
    if (pen.style() != Qt::NoPen) {
        if (pen.brush().gradient()) {
            reportUnsupported(shape, u"gradient stroke"_s);
        } else if (pen.brush().style() == Qt::TexturePattern) {
            reportUnsupported(shape, shape->strokePatternId().isEmpty() ? u"diamond gradient stroke"_s
                                                                        : u"pattern stroke"_s);
        } else {
            // outputShape() draws no stroke on a gradient-filled rectangle or
            // path, nor on a shape without a path
            bool omitted = false;
            switch (path.type) {
            case QPsdAbstractLayerItem::PathInfo::Rectangle:
            case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
                omitted = !ellipse && shape->gradient();
                break;
            case QPsdAbstractLayerItem::PathInfo::Path:
                omitted = g;
                break;
            default:
                omitted = true;
                break;
            }
            if (omitted) {
                reportUnsupported(shape, u"stroke"_s);
            } else {
                // The stroke is drawn as a solid line. A Path writes its caps
                // and joins (stroke-line-cap, stroke-line-join); the elliptic
                // Path is one smooth closed curve, where neither shows; a
                // Rectangle's border has mitred corners only. A Path, and the
                // elliptic Path, centre the stroke on the outline; a
                // Rectangle's border and a Path's stroke take the colour
                // without its alpha
                const bool isPath = ellipse || path.type == QPsdAbstractLayerItem::PathInfo::Path;
                if (pen.style() != Qt::SolidLine)
                    reportUnsupported(shape, u"stroke dash"_s);
                if (path.type == QPsdAbstractLayerItem::PathInfo::Rectangle) {
                    if (pen.joinStyle() == Qt::RoundJoin)
                        reportUnsupported(shape, u"stroke join Round"_s);
                    else if (pen.joinStyle() == Qt::BevelJoin)
                        reportUnsupported(shape, u"stroke join Bevel"_s);
                }
                if (isPath) {
                    if (shape->strokeAlignment() == QPsdShapeLayerItem::StrokeInside)
                        reportUnsupported(shape, u"stroke alignment Inside"_s);
                    else if (shape->strokeAlignment() == QPsdShapeLayerItem::StrokeOutside)
                        reportUnsupported(shape, u"stroke alignment Outside"_s);
                }
                if (!ellipse && pen.color().alpha() < 255)
                    reportUnsupported(shape, u"stroke opacity"_s);
            }
        }
    }

    if (shape->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None) {
        if (shape->vectorMaskDensity() < 255)
            reportUnsupported(shape, u"vector mask density"_s);
        if (shape->vectorMaskFeather() > 0)
            reportUnsupported(shape, u"vector mask feather"_s);
    }
}

bool QPsdExporterSlintPlugin::converTo(Element *element, ImportData *imports, const QPsdExporterTreeItemModel::ExportHint &hint) const
{
    switch (hint.baseElement) {
    case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
        element->type = "Rectangle";
        break;
    case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted:
        element->properties.insert("primary", (hint.baseElement == QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted));
        Q_FALLTHROUGH();
    case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
        (*imports)["std-widgets.slint"].insert("Button");
        element->type = "Button";
        break;
    }
    return true;
};

bool QPsdExporterSlintPlugin::outputPath(const QPainterPath &path, Element *element) const
{
    switch (path.fillRule()) {
    case Qt::OddEvenFill:
        element->properties.insert("fill-rule", "evenodd");
        break;
    case Qt::WindingFill:
        element->properties.insert("fill-rule", "nonzero");
        break;
    }

    const auto commands = pathToCommands(path, horizontalScale, verticalScale);
    for (const auto &cmd : commands) {
        switch (cmd.type) {
        case PathCommand::MoveTo: {
            Element moveTo;
            moveTo.type = "MoveTo";
            moveTo.properties.insert("x", slintPathNumber(cmd.x));
            moveTo.properties.insert("y", slintPathNumber(cmd.y));
            element->children.append(moveTo);
            break; }
        case PathCommand::LineTo: {
            Element lineTo;
            lineTo.type = "LineTo";
            lineTo.properties.insert("x", slintPathNumber(cmd.x));
            lineTo.properties.insert("y", slintPathNumber(cmd.y));
            element->children.append(lineTo);
            break; }
        case PathCommand::CubicTo: {
            Element cubicTo;
            cubicTo.type = "CubicTo";
            cubicTo.properties.insert("control-1-x", slintPathNumber(cmd.c1x));
            cubicTo.properties.insert("control-1-y", slintPathNumber(cmd.c1y));
            cubicTo.properties.insert("control-2-x", slintPathNumber(cmd.c2x));
            cubicTo.properties.insert("control-2-y", slintPathNumber(cmd.c2y));
            cubicTo.properties.insert("x", slintPathNumber(cmd.x));
            cubicTo.properties.insert("y", slintPathNumber(cmd.y));
            element->children.append(cubicTo);
            break; }
        case PathCommand::Close:
            break;
        }
    }
    return true;
};

bool QPsdExporterSlintPlugin::saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const
{
    QFile file(dir.absoluteFilePath(baseName + ".slint"));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QTextStream out(&file);

    writeLicenseHeader(out);

    for (auto i = imports.cbegin(), end = imports.cend(); i != end; ++i) {
        out << "import {" << i.value().values().join(", ") << "} from \"" << i.key() << "\";\n";
    }

    if (element->type.isEmpty())
        element->type = u"export component %1"_s.arg(baseName);
    else
        element->type = u"export component %1 inherits %2"_s.arg(baseName, element->type);

    std::function<bool(const Element *, int)> traverseElement;
    traverseElement = [&](const Element *element, int level) -> bool {
        if (element->id.isEmpty())
            out << QByteArray(level * 4, ' ') << element->type << " {\n";
        else
            out << QByteArray(level * 4, ' ') << element->id << " := " << element->type << " {\n";
        level++;

        // API
        if (level == 1) {
            QList<Export> list = exports;
            std::sort(list.begin(), list.end(), [&](const Export &a, const Export &b) {
                if (a.type == "callback" && b.type != "callback")
                    return false;
                if (a.type != "callback" && b.type == "callback")
                    return true;
                if (a.id == b.id)
                    return a.name < b.name;
                return a.id < b.id;
            });
            for (const auto &entry: list) {
                if (entry.type == "callback") {
                    out << QByteArray(level * 4, ' ') << u"%1 %2-%3 <=> %2.%3;\n"_s.arg(entry.type, entry.id, entry.name);
                } else {
                    auto value = entry.value;
                    QString text;
                    switch (value.typeId()) {
                    case QMetaType::QString:
                        text = value.toString();
                        break;
                    case QMetaType::Bool:
                        text = value.toBool() ? "true" : "false";
                        break;
                    default:
                        qWarning() << entry.type << "not supported" << value;
                    }
                    out << QByteArray(level * 4, ' ') << u"in-out property<%1> %2-%3: %4;\n"_s.arg(entry.type, entry.id, entry.name, text);
                }
            }
        }

        // property
        auto keys = element->properties.keys();
        std::sort(keys.begin(), keys.end(), std::less<QString>());
        for (const auto &key : keys) {
            QString valueAsText;
            // check if the property is exported, if so point it
            for (const auto &entry : exports) {
                if (entry.type != "callback" && entry.id == element->id && entry.name == key) {
                    valueAsText = u"root.%1-%2"_s.arg(entry.id, entry.name);
                    break;
                }
            }

            if (valueAsText.isEmpty()) {
                const auto value = element->properties.value(key);
                switch (value.typeId()) {
                case QMetaType::QString:
                    valueAsText = value.toString();
                    break;
                case QMetaType::Int:
                    valueAsText = QString::number(value.toInt());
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
            }
            out << QByteArray(level * 4, ' ') << key << ": " << valueAsText << ";\n";
        }

        // children
        for (const auto &child : element->children) {
            traverseElement(&child, level);
        }
        level--;
        out << QByteArray(level * 4, ' ') << "}\n";
        return true;
    };

    return traverseElement(element, 0);
};

QT_END_NAMESPACE

#include "slint.moc"
