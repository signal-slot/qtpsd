// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtPsdExporter/qpsdimagestore.h>

#include "lvglgradientstops.h"
#include <QtPsdGui/qpsdgradientsampler.h>

#include <QtCore/QCborMap>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QHash>
#include <QtCore/QProcess>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTextStream>
#include <QtCore/QtEndian>
#include <QtCore/QtMath>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <QtGui/QBrush>
#include <QtGui/QConicalGradient>
#include <QtGui/QFontMetrics>
#include <QtGui/QImageReader>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>
#include <QtGui/QRadialGradient>
#include <QtGui/QRawFont>

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdPlacedLayerData>
#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/qpsdbevleffect.h>
#include <QtPsdCore/qpsdiglweffect.h>
#include <QtPsdCore/qpsdoglweffect.h>
#include <QtPsdCore/qpsdenum.h>
#include <QtPsdCore/qpsdshadoweffect.h>
#include <QtPsdCore/qpsdtypetoolobjectsetting.h>
#include <QtPsdCore/qpsdunitfloat.h>
#include <QtPsdCore/qpsdvectorstrokedata.h>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/qpsdadjustments.h>
#include <QtPsdGui/qpsdguiglobal.h>
#include <QtPsdGui/qpsdlistmarker.h>

QT_BEGIN_NAMESPACE

// What LVGL draws natively: blend modes Multiply, Additive (Linear Dodge),
// Subtractive and Difference, on layers and groups (a group with a blend
// mode is rendered into a layer of its own), and Screen, Linear Burn and
// Hard Light as passes of those, Overlay, Darken and Lighten as passes over
// a copy of the backdrop (appendBlendRecipe; some other modes are drawn as
// the nearest such form, or as a stack fitted on the colours beneath,
// appendBlendFit, and still reported). LVGL has no adjustment layers
// (they are drawn as blend-mode overlays fitted on the covered colours,
// outputAdjustment),
// no clipping masks, no masks on labels or groups and of the layer effects
// only a stroke, a color overlay and, on box-shaped shapes and opaque pixel
// layers, one drop shadow or outer glow as the object's box shadow
// (outputBoxShadow, outputPixelBoxShadow; both together, and the drop shadow
// of a text, as objects behind it, outputShadowObjects) and one gradient
// overlay as its background gradient (gradientOverlay). What
// it cannot draw stays unsupported: the layer keeps its native object, only
// the attribute is left out and reported (reportUnsupported). Nothing is
// baked from the Photoshop-merged composite.

namespace {

// One enabled layer effect of a layer
enum class LvglEffect {
    DropShadow, InnerShadow, OuterGlow, InnerGlow, BevelEmboss, Satin,
    ColorOverlay, GradientOverlay, PatternOverlay, Stroke,
};

QString lvglEffectName(LvglEffect effect)
{
    switch (effect) {
    case LvglEffect::DropShadow: return u"drop shadow effect"_s;
    case LvglEffect::InnerShadow: return u"inner shadow effect"_s;
    case LvglEffect::OuterGlow: return u"outer glow effect"_s;
    case LvglEffect::InnerGlow: return u"inner glow effect"_s;
    case LvglEffect::BevelEmboss: return u"bevel and emboss effect"_s;
    case LvglEffect::Satin: return u"satin effect"_s;
    case LvglEffect::ColorOverlay: return u"color overlay effect"_s;
    case LvglEffect::GradientOverlay: return u"gradient overlay effect"_s;
    case LvglEffect::PatternOverlay: return u"pattern overlay effect"_s;
    case LvglEffect::Stroke: return u"stroke effect"_s;
    }
    return {};
}

// The enabled layer effects (lmfx, lfx2 or the legacy lrFX), each kind once,
// in Photoshop's panel order. The parsed effect values of the layer item are
// added too, for layers that do not come from a PSD file.
QList<LvglEffect> lvglLayerEffects(const QPsdAbstractLayerItem *item)
{
    QList<LvglEffect> ret;
    if (!item)
        return ret;
    const auto add = [&ret](LvglEffect e) {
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
            LvglEffect effect;
            bool enabledByDefault;
        };
        static const Kind kinds[] = {
            { "DrSh", "dropShadowMulti", LvglEffect::DropShadow, true },
            { "IrSh", "innerShadowMulti", LvglEffect::InnerShadow, false },
            { "OrGl", nullptr, LvglEffect::OuterGlow, false },
            { "IrGl", nullptr, LvglEffect::InnerGlow, false },
            { "ebbl", nullptr, LvglEffect::BevelEmboss, false },
            { "ChFX", nullptr, LvglEffect::Satin, false },
            { "SoFi", "solidFillMulti", LvglEffect::ColorOverlay, false },
            { "GrFl", "gradientFillMulti", LvglEffect::GradientOverlay, false },
            { "patternFill", nullptr, LvglEffect::PatternOverlay, false },
            { "FrFX", "frameFXMulti", LvglEffect::Stroke, false },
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
                add(e.type() == QPsdAbstractEffect::InnerShadow ? LvglEffect::InnerShadow : LvglEffect::DropShadow);
        } else if (v.metaType() == QMetaType::fromType<QPsdIglwEffect>()) {
            if (v.value<QPsdIglwEffect>().isEnabled())
                add(LvglEffect::InnerGlow);
        } else if (v.metaType() == QMetaType::fromType<QPsdOglwEffect>()) {
            if (v.value<QPsdOglwEffect>().isEnabled())
                add(LvglEffect::OuterGlow);
        } else if (v.metaType() == QMetaType::fromType<QPsdBevlEffect>()) {
            if (v.value<QPsdBevlEffect>().isEnabled())
                add(LvglEffect::BevelEmboss);
        } else if (v.metaType() == QMetaType::fromType<QPsdSofiEffect>()) {
            if (v.value<QPsdSofiEffect>().isEnabled())
                add(LvglEffect::ColorOverlay);
        }
    }
    if (!item->dropShadow().isEmpty())
        add(LvglEffect::DropShadow);
    if (!item->innerShadow().isEmpty())
        add(LvglEffect::InnerShadow);
    if (!item->innerGlow().isEmpty())
        add(LvglEffect::InnerGlow);
    if (!item->satin().isEmpty())
        add(LvglEffect::Satin);
    if (item->hasGradientOverlay())
        add(LvglEffect::GradientOverlay);
    if (item->patternFill())
        add(LvglEffect::PatternOverlay);
    if (!item->borders().isEmpty())
        add(LvglEffect::Stroke);
    return ret;
}

// LVGL's style_shadow_width per pixel of Photoshop's blur (size * (1 -
// spread)). Calibrated against the Photoshop composites of psd-zoo
// effect/drop_shadow, drop_shadow_knockout, scaled and
// multiple_styled_layers (box-shaped layers): 2.0 has the least error, the
// whole blur outside the grown box as in Photoshop.
constexpr double lvglShadowBlurScale = 2.0;

// One enabled drop shadow or outer glow of a layer, as Photoshop stores it
struct LvglShadow {
    bool glow = false;
    QColor color;
    QPsdBlend::Mode blendMode = QPsdBlend::Multiply;
    qreal opacity = 1;   // 0..1
    qreal angle = 120;   // degrees, the global light applied
    qreal distance = 0;  // px
    qreal size = 0;      // px
    qreal spread = 0;    // 0..1 (drop shadow spread, outer glow spread)
    qreal noise = 0;     // 0..1
    bool linearContour = true;
    bool knockout = true; // Layer Knocks Out Drop Shadow
    bool gradientGlow = false;
};

qreal lvglDescriptorNumber(const QHash<QByteArray, QVariant> &data, const char *key, qreal fallback = 0)
{
    const QVariant v = data.value(key);
    if (v.metaType() == QMetaType::fromType<QPsdUnitFloat>())
        return v.value<QPsdUnitFloat>().value();
    bool ok = false;
    const qreal d = v.toDouble(&ok);
    return ok && std::isfinite(d) ? d : fallback;
}

// The color of an effect descriptor (RGBC, Grsc, CMYC or HSBC)
QColor lvglDescriptorColor(const QHash<QByteArray, QVariant> &data, const QColor &fallback)
{
    const QVariant v = data.value("Clr ");
    if (!v.canConvert<QPsdDescriptor>())
        return fallback;
    const auto descriptor = v.value<QPsdDescriptor>();
    const auto c = descriptor.data();
    const auto unit = [&](const char *key, qreal scale) {
        return std::clamp(lvglDescriptorNumber(c, key) / scale, 0.0, 1.0);
    };
    if (descriptor.classID() == "Grsc") {
        const qreal k = unit("Gry ", 100);
        return QColor::fromRgbF(1 - k, 1 - k, 1 - k);
    }
    if (descriptor.classID() == "CMYC")
        return QColor::fromCmykF(unit("Cyn ", 100), unit("Mgnt", 100), unit("Ylw ", 100), unit("Blck", 100)).toRgb();
    if (descriptor.classID() == "HSBC")
        return QColor::fromHsvF(unit("H   ", 360), unit("Strt", 100), unit("Brgh", 100)).toRgb();
    return QColor::fromRgbF(unit("Rd  ", 255), unit("Grn ", 255), unit("Bl  ", 255));
}

// Is the contour (transfer curve, TrnS) of an effect the linear default
bool lvglLinearContour(const QHash<QByteArray, QVariant> &data, const char *key = "TrnS")
{
    const QVariant v = data.value(key);
    if (!v.canConvert<QPsdDescriptor>())
        return true;
    const auto points = v.value<QPsdDescriptor>().data().value("Crv ").toList();
    for (const auto &point : points) {
        const auto p = point.value<QPsdDescriptor>().data();
        if (qAbs(lvglDescriptorNumber(p, "Hrzn") - lvglDescriptorNumber(p, "Vrtc")) > 0.5)
            return false;
    }
    return true;
}

// The enabled drop shadows (glow false) or outer glows (glow true) of the
// layer, in Photoshop's order: from lmfx (every instance) or lfx2, the global
// light applied; for a layer without those, its parsed drop shadow
// (QPsdAbstractLayerItem::dropShadow()). The legacy lrFX effects give none:
// they stay reported.
QList<LvglShadow> lvglShadows(const QPsdAbstractLayerItem *item, bool glow, qreal globalAngle)
{
    QList<LvglShadow> ret;
    const auto info = item->record().additionalLayerInformation();
    QByteArray key;
    if (info.contains("lmfx"))
        key = "lmfx";
    else if (info.contains("lfx2"))
        key = "lfx2";
    if (!key.isEmpty() && info.value(key).canConvert<QPsdDescriptor>()) {
        const auto fx = info.value(key).value<QPsdDescriptor>().data();
        if (!fx.value("masterFXSwitch", true).toBool())
            return ret;
        if (key == "lmfx"_ba && info.value("lfx2").canConvert<QPsdDescriptor>()
            && !info.value("lfx2").value<QPsdDescriptor>().data().value("masterFXSwitch", true).toBool())
            return ret;
        QVariantList entries;
        if (!glow && fx.contains("dropShadowMulti"))
            entries = fx.value("dropShadowMulti").toList();
        else if (fx.contains(glow ? "OrGl" : "DrSh"))
            entries.append(fx.value(glow ? "OrGl" : "DrSh"));
        for (const auto &entry : std::as_const(entries)) {
            if (!entry.canConvert<QPsdDescriptor>())
                continue;
            const auto data = entry.value<QPsdDescriptor>().data();
            if (!data.value("enab", !glow).toBool())
                continue;
            LvglShadow s;
            s.glow = glow;
            s.color = lvglDescriptorColor(data, glow ? QColor(255, 255, 190) : QColor(Qt::black));
            const QByteArray mode = data.value("Md  ").value<QPsdEnum>().value();
            s.blendMode = mode.isEmpty() ? (glow ? QPsdBlend::Screen : QPsdBlend::Multiply) : QPsdBlend::from(mode);
            s.opacity = std::clamp(lvglDescriptorNumber(data, "Opct", 100) / 100, 0.0, 1.0);
            s.angle = data.value("uglg", false).toBool() ? globalAngle : lvglDescriptorNumber(data, "lagl", 120);
            s.distance = glow ? 0 : std::clamp(lvglDescriptorNumber(data, "Dstn"), 0.0, 30000.0);
            s.size = std::clamp(lvglDescriptorNumber(data, "blur"), 0.0, 250.0);
            s.spread = std::clamp(lvglDescriptorNumber(data, "Ckmt") / 100, 0.0, 1.0);
            s.noise = std::clamp(lvglDescriptorNumber(data, "Nose") / 100, 0.0, 1.0);
            s.linearContour = lvglLinearContour(data);
            s.knockout = data.value("layerConceals", true).toBool();
            // An outer glow filled with a gradient instead of its color
            s.gradientGlow = glow && data.contains("Grad") && !data.contains("Clr ");
            ret.append(s);
        }
    }
    if (ret.isEmpty() && !glow && !item->dropShadow().isEmpty()) {
        const QCborMap m = item->dropShadow();
        LvglShadow s;
        s.color = QColor(m.value("color"_L1).toString());
        if (!s.color.isValid())
            s.color = Qt::black;
        const QString mode = m.value("mode"_L1).toString();
        s.blendMode = mode.isEmpty() ? QPsdBlend::Multiply : QPsdBlend::from(mode.toLatin1());
        s.opacity = std::clamp(m.value("opacity"_L1).toDouble(1.0), 0.0, 1.0);
        s.angle = m.value("useGlobalLight"_L1).toBool() ? globalAngle : m.value("angle"_L1).toDouble(120);
        s.distance = qMax(0.0, m.value("distance"_L1).toDouble());
        s.size = qMax(0.0, m.value("size"_L1).toDouble());
        s.spread = std::clamp(m.value("spread"_L1).toDouble(), 0.0, 1.0);
        s.noise = std::clamp(m.value("noise"_L1).toDouble(), 0.0, 1.0);
        s.knockout = m.value("layerConceals"_L1).toBool(true);
        ret.append(s);
    }
    return ret;
}

// One enabled inner shadow or inner glow of a layer, as Photoshop stores it
struct LvglInnerEffect {
    bool glow = false;
    QColor color;
    QPsdBlend::Mode blendMode = QPsdBlend::Multiply;
    qreal opacity = 1;   // 0..1
    qreal angle = 120;   // degrees, the global light applied (inner shadow)
    qreal distance = 0;  // px (inner shadow)
    qreal size = 0;      // px
    qreal choke = 0;     // 0..1
    qreal noise = 0;     // 0..1
    bool linearContour = true; // a linear contour (and, for a glow, the calibrated range)
    bool center = false; // inner glow source: center (SrcC) instead of edge
    bool softer = true;  // inner glow technique: Softer (SfBL) instead of Precise
    bool gradientGlow = false;
};

// The layer's lmfx or lfx2 effects descriptor; empty when its effects are
// switched off
QHash<QByteArray, QVariant> lvglEffectsData(const QPsdAbstractLayerItem *item)
{
    const auto info = item->record().additionalLayerInformation();
    const QByteArray key = info.contains("lmfx") ? "lmfx"_ba : info.contains("lfx2") ? "lfx2"_ba : QByteArray();
    if (key.isEmpty() || !info.value(key).canConvert<QPsdDescriptor>())
        return {};
    const auto fx = info.value(key).value<QPsdDescriptor>().data();
    if (!fx.value("masterFXSwitch", true).toBool())
        return {};
    if (key == "lmfx"_ba && info.value("lfx2").canConvert<QPsdDescriptor>()
        && !info.value("lfx2").value<QPsdDescriptor>().data().value("masterFXSwitch", true).toBool())
        return {};
    return fx;
}

// The enabled inner shadows (glow false, every instance of
// innerShadowMulti) or the inner glow (glow true) of the layer's lmfx or lfx2
// descriptor, in Photoshop's order; none when its effects are switched off.
// The legacy lrFX effects give none: they stay reported.
QList<LvglInnerEffect> lvglInnerEffects(const QPsdAbstractLayerItem *item, bool glow, qreal globalAngle)
{
    QList<LvglInnerEffect> ret;
    const auto fx = lvglEffectsData(item);
    QVariantList entries;
    if (!glow && fx.contains("innerShadowMulti"))
        entries = fx.value("innerShadowMulti").toList();
    else if (fx.contains(glow ? "IrGl" : "IrSh"))
        entries.append(fx.value(glow ? "IrGl" : "IrSh"));
    for (const auto &entry : std::as_const(entries)) {
        if (!entry.canConvert<QPsdDescriptor>())
            continue;
        const auto data = entry.value<QPsdDescriptor>().data();
        if (!data.value("enab", false).toBool())
            continue;
        LvglInnerEffect e;
        e.glow = glow;
        e.color = lvglDescriptorColor(data, glow ? QColor(255, 255, 190) : QColor(Qt::black));
        const QByteArray mode = data.value("Md  ").value<QPsdEnum>().value();
        e.blendMode = mode.isEmpty() ? (glow ? QPsdBlend::Screen : QPsdBlend::Multiply) : QPsdBlend::from(mode);
        e.opacity = std::clamp(lvglDescriptorNumber(data, "Opct", 100) / 100, 0.0, 1.0);
        e.angle = data.value("uglg", false).toBool() ? globalAngle : lvglDescriptorNumber(data, "lagl", 120);
        e.distance = glow ? 0 : std::clamp(lvglDescriptorNumber(data, "Dstn"), 0.0, 30000.0);
        e.size = std::clamp(lvglDescriptorNumber(data, "blur"), 0.0, 250.0);
        e.choke = std::clamp(lvglDescriptorNumber(data, "Ckmt") / 100, 0.0, 1.0);
        e.noise = std::clamp(lvglDescriptorNumber(data, "Nose") / 100, 0.0, 1.0);
        e.center = glow && data.value("glwS").value<QPsdEnum>().value() == "SrcC";
        // The ranges the two sources are calibrated with: effect/inner_glow
        // stores 50%, effect/inner_glow_center 100%
        e.linearContour = lvglLinearContour(data)
                          && (!glow || qAbs(lvglDescriptorNumber(data, "Inpr", 50) - (e.center ? 100 : 50)) < 0.5);
        e.softer = data.value("GlwT").value<QPsdEnum>().value() != "PrBL";
        e.gradientGlow = glow && data.contains("Grad") && !data.contains("Clr ");
        ret.append(e);
    }
    return ret;
}

// The enabled inverted satin of the layer's lmfx or lfx2 descriptor, with its
// own angle (Photoshop has no global light for it); none for one that is not
// inverted, which has no calibrated native form
std::optional<LvglInnerEffect> lvglInvertedSatin(const QPsdAbstractLayerItem *item)
{
    const QVariant v = lvglEffectsData(item).value("ChFX");
    if (!v.canConvert<QPsdDescriptor>())
        return std::nullopt;
    const auto data = v.value<QPsdDescriptor>().data();
    if (!data.value("enab", false).toBool() || !data.value("Invr", false).toBool())
        return std::nullopt;
    LvglInnerEffect e;
    e.color = lvglDescriptorColor(data, QColor(Qt::black));
    const QByteArray mode = data.value("Md  ").value<QPsdEnum>().value();
    e.blendMode = mode.isEmpty() ? QPsdBlend::Multiply : QPsdBlend::from(mode);
    e.opacity = std::clamp(lvglDescriptorNumber(data, "Opct", 100) / 100, 0.0, 1.0);
    e.angle = lvglDescriptorNumber(data, "lagl", 19);
    e.distance = std::clamp(lvglDescriptorNumber(data, "Dstn"), 0.0, 30000.0);
    e.size = std::clamp(lvglDescriptorNumber(data, "blur"), 0.0, 250.0);
    e.linearContour = lvglLinearContour(data, "MpgS");
    return e;
}

// The enabled bevel and emboss of a layer that LVGL has a form for
struct LvglBevel {
    LvglInnerEffect highlight; // color, blend mode and opacity only
    LvglInnerEffect shadow;    // the same
    qreal radius = 0;    // px, how far it reaches into the layer
    qreal angle = 90;    // degrees, the global light applied
    qreal altitude = 30; // degrees
    bool outside = false;    // Photoshop shades as far outside the layer too
    bool calibrated = false; // nothing but, at most, the part outside is missing
};

// The bevel of the layer's lmfx or lfx2 descriptor: technique Smooth of the
// styles Inner Bevel, Emboss and Pillow Emboss, with a depth of 100% and no
// softening; none for any other. Calibrated are the values psd-zoo bevel/ has:
// the light at 90 degrees, altitude 30, direction Up, no contours, no texture.
std::optional<LvglBevel> lvglBevel(const QPsdAbstractLayerItem *item, qreal globalAngle, qreal globalAltitude)
{
    const QVariant v = lvglEffectsData(item).value("ebbl");
    if (!v.canConvert<QPsdDescriptor>())
        return std::nullopt;
    const auto data = v.value<QPsdDescriptor>().data();
    const auto enumValue = [&](const char *key) { return data.value(key).value<QPsdEnum>().value(); };
    if (!data.value("enab", false).toBool() || enumValue("bvlT") != "SfBL"
        || qAbs(lvglDescriptorNumber(data, "srgR", 100) - 100) > 0.5 || lvglDescriptorNumber(data, "Sftn") > 0)
        return std::nullopt;
    LvglBevel b;
    const qreal size = std::clamp(lvglDescriptorNumber(data, "blur"), 0.0, 250.0);
    const QByteArray style = enumValue("bvlS");
    if (style == "InrB") {
        b.radius = size;
    } else if (style == "Embs" || style == "PlEb") {
        // Half of it inside the layer, a half pixel rounded up
        b.radius = std::floor((size + 1) / 2);
        b.outside = true;
    } else {
        return std::nullopt; // Outer Bevel, Stroke Emboss
    }
    const bool global = data.value("uglg", false).toBool();
    b.angle = global ? globalAngle : lvglDescriptorNumber(data, "lagl", 120);
    b.altitude = std::clamp(global ? globalAltitude : lvglDescriptorNumber(data, "Lald", 30), 0.0, 90.0);
    const bool down = enumValue("bvlD") == "Out ";
    b.calibrated = qAbs(b.angle - 90) < 0.5 && qAbs(b.altitude - 30) < 0.5 && !down && lvglLinearContour(data)
                   && !data.value("useShape", false).toBool() && !data.value("useTexture", false).toBool();
    // A dent is lit from the other side
    if (down)
        b.angle += 180;
    const auto paint = [&](const char *color, const char *mode, const char *opacity, const QColor &fallback,
                           QPsdBlend::Mode blendMode) {
        LvglInnerEffect e;
        e.color = lvglDescriptorColor({ { "Clr ", data.value(color) } }, fallback);
        e.blendMode = enumValue(mode).isEmpty() ? blendMode : QPsdBlend::from(enumValue(mode));
        e.opacity = std::clamp(lvglDescriptorNumber(data, opacity, 75) / 100, 0.0, 1.0);
        return e;
    };
    b.highlight = paint("hglC", "hglM", "hglO", QColor(Qt::white), QPsdBlend::Screen);
    b.shadow = paint("sdwC", "sdwM", "sdwO", QColor(Qt::black), QPsdBlend::Multiply);
    return b;
}

// Is every pixel of the layer image opaque: its alpha is then the layer box
bool lvglOpaqueImage(const QImage &image)
{
    if (image.isNull())
        return false;
    if (!image.hasAlphaChannel())
        return true;
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < argb.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x) {
            if (qAlpha(line[x]) < 255)
                return false;
        }
    }
    return true;
}

// The one color of an image whose visible pixels are all opaque and equal;
// none for any other image
std::optional<QColor> lvglFlatImageColor(const QImage &image)
{
    if (image.isNull())
        return std::nullopt;
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    std::optional<QRgb> flat;
    for (int y = 0; y < argb.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x) {
            if (qAlpha(line[x]) == 0)
                continue;
            if (qAlpha(line[x]) < 255 || line[x] != flat.value_or(line[x]))
                return std::nullopt;
            flat = line[x];
        }
    }
    return flat ? std::make_optional(QColor(*flat)) : std::nullopt;
}

// Photoshop's blend of color over base, both opaque: painted in Normal mode
// at an opacity, the result looks like color painted over base in the blend
// mode at that opacity. The modes that Photoshop fades in their own way (Color
// Burn, Linear Burn, Color Dodge, Linear Dodge, Difference) have it at full
// opacity only. None for the modes without a formula known to be Photoshop's
// (Soft Light, Vivid Light, Linear Light, Hard Mix, Dissolve and the modes
// that mix the channels): they stay reported.
std::optional<QColor> lvglBlendedColor(const QColor &base, const QColor &color, QPsdBlend::Mode mode, bool fullOpacity)
{
    switch (mode) {
    case QPsdBlend::Normal:
    case QPsdBlend::Invalid:
        return color;
    case QPsdBlend::Darken:
    case QPsdBlend::Multiply:
    case QPsdBlend::Lighten:
    case QPsdBlend::Screen:
    case QPsdBlend::Overlay:
    case QPsdBlend::HardLight:
    case QPsdBlend::PinLight:
    case QPsdBlend::Exclusion:
    case QPsdBlend::Subtract:
    case QPsdBlend::Divide:
        break;
    case QPsdBlend::ColorBurn:
    case QPsdBlend::LinearBurn:
    case QPsdBlend::ColorDodge:
    case QPsdBlend::LinearDodge:
    case QPsdBlend::Difference:
        if (!fullOpacity)
            return std::nullopt;
        break;
    default:
        return std::nullopt;
    }
    QImage result(1, 1, QImage::Format_ARGB32_Premultiplied);
    result.fill(base);
    QImage source(1, 1, QImage::Format_ARGB32_Premultiplied);
    source.fill(color);
    QtPsdGui::customBlend(result, source, mode, 1.0);
    return result.pixelColor(0, 0);
}

// The enabled gradient overlays (GrFl, gradientFillMulti) of the layer's
// lmfx or lfx2 descriptor, in Photoshop's order; none when its effects are
// switched off
QList<QHash<QByteArray, QVariant>> lvglGradientOverlays(const QPsdAbstractLayerItem *item)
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
    if (key == "lmfx"_ba && info.value("lfx2").canConvert<QPsdDescriptor>()
        && !info.value("lfx2").value<QPsdDescriptor>().data().value("masterFXSwitch", true).toBool())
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

// The descriptor of the top-most enabled stroke effect (frameFXMulti or FrFX
// of lmfx, else FrFX of lfx2), the one QPsdAbstractLayerItem::border() holds
std::optional<QPsdDescriptor> lvglStrokeDescriptor(const QPsdAbstractLayerItem *item)
{
    const auto info = item->record().additionalLayerInformation();
    QVariantList frames;
    if (info.value("lmfx").canConvert<QPsdDescriptor>()) {
        const auto lmfx = info.value("lmfx").value<QPsdDescriptor>().data();
        frames = lmfx.value("frameFXMulti").toList();
        if (frames.isEmpty() && lmfx.contains("FrFX"))
            frames.append(lmfx.value("FrFX"));
    }
    if (frames.isEmpty() && info.value("lfx2").canConvert<QPsdDescriptor>()) {
        const auto lfx2 = info.value("lfx2").value<QPsdDescriptor>().data();
        if (lfx2.contains("FrFX"))
            frames.append(lfx2.value("FrFX"));
    }
    for (const auto &frame : std::as_const(frames)) {
        if (!frame.canConvert<QPsdDescriptor>())
            continue;
        const auto descriptor = frame.value<QPsdDescriptor>();
        if (descriptor.data().value("enab", false).toBool())
            return descriptor;
    }
    return std::nullopt;
}

// The top-most enabled Normal color overlay, which LVGL can draw as a
// recolor (images) or a mixed text color (labels)
// The color overlays of item->effects() that Photoshop draws: with lfx2 or
// lmfx, the entries QPsdAbstractLayerItem parsed from it (it adds enabled
// ones only, and leaves the enabled flag unset); otherwise the enabled
// legacy lrFX entries
QList<QPsdSofiEffect> lvglColorOverlays(const QPsdAbstractLayerItem *item)
{
    QList<QPsdSofiEffect> ret;
    const auto info = item->record().additionalLayerInformation();
    const bool descriptors = info.contains("lfx2") || info.contains("lmfx");
    if (descriptors && !lvglLayerEffects(item).contains(LvglEffect::ColorOverlay))
        return ret;
    for (const auto &effect : item->effects()) {
        if (effect.metaType() != QMetaType::fromType<QPsdSofiEffect>())
            continue;
        const auto sofi = effect.value<QPsdSofiEffect>();
        if (descriptors || sofi.isEnabled())
            ret.append(sofi);
    }
    return ret;
}

std::optional<QPsdSofiEffect> lvglNormalColorOverlay(const QPsdAbstractLayerItem *item)
{
    const auto overlays = lvglColorOverlays(item);
    if (overlays.size() == 1
        && (overlays.first().blendMode() == QPsdBlend::Mode::Normal || overlays.first().blendMode() == QPsdBlend::Mode::Invalid))
        return overlays.first();
    return std::nullopt;
}

// Does the layer have more than one color overlay (solidFillMulti)?
bool lvglHasSeveralColorOverlays(const QPsdAbstractLayerItem *item)
{
    return lvglColorOverlays(item).size() > 1;
}

QString lvglBlendName(QPsdBlend::Mode mode)
{
    // Photoshop's names, as in its Layers panel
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

bool lvglIsPlainBlend(QPsdBlend::Mode mode)
{
    return mode == QPsdBlend::Normal || mode == QPsdBlend::PassThrough || mode == QPsdBlend::Invalid;
}

// The blend mode of a group: Photoshop stores it in the section divider
// (lsdk, else lsct), and the layer record of a Pass Through group may still
// say Normal, so the record is only the last resort
QPsdBlend::Mode lvglGroupBlendMode(const QPsdAbstractLayerItem *group)
{
    const auto ali = group->record().additionalLayerInformation();
    for (const QByteArray &key : { QByteArray("lsdk"), QByteArray("lsct") }) {
        if (ali.contains(key)) {
            const auto mode = ali.value(key).value<QPsdSectionDividerSetting>().key();
            if (mode != QPsdBlend::Invalid)
                return mode;
        }
    }
    return group->record().blendMode();
}

// What of a text layer's transform and glyph scale the label draws with
// style_transform_rotation / style_transform_scale_x/y about a pivot on the
// first baseline (applyTextTransform), and what stays left out.
// QPsdTextLayerItem already sizes the font by the transform's scale across
// the baseline, so the transform adds its rotation and the ratio of the
// scale along the baseline to it; glyph scale (Photoshop's Horizontal and
// Vertical Scale) multiplies in. Only point text horizontal, unwarped and
// not on a path is transformed: a paragraph box is stored as the document
// bounding box of the rotated frame, which has no unrotated size.
struct LvglTextTransform
{
    bool drawn = false;           // the label gets a transform
    qreal rotation = 0;           // degrees, clockwise on screen
    qreal scaleX = 1;
    qreal scaleY = 1;
    bool rotationOmitted = false; // "text transform rotation"
    bool transformOmitted = false; // "text transform": skew, mirror or scale not drawn
    bool glyphScaleOmitted = false; // "glyph scale"
};

// Where the items of a text's lists stand (lvglListLayout), px from the
// paragraph start
struct LvglListLayout
{
    struct Marker
    {
        qsizetype run = 0;  // index of the item's first run
        qreal x = 0;        // start of the marker's column
        qreal textX = 0;    // start of the item's text
        qreal column = 0;   // width of the marker
        bool drawn = false; // else reported as "list marker"
    };
    QList<int> indents;     // per run, whole px; empty when none is drawn
    QList<Marker> markers;
    bool centered = false;  // else left-aligned
};

LvglTextTransform lvglTextTransform(const QPsdTextLayerItem *text)
{
    LvglTextTransform r;
    const QTransform t = text->transform();
    const qreal angle = text->rotationAngle();
    const bool rotated = qAbs(angle) > 0.01;
    const bool linear = qAbs(t.m11() - 1.0) > 0.001 || qAbs(t.m22() - 1.0) > 0.001
        || qAbs(t.m12()) > 0.001 || qAbs(t.m21()) > 0.001;

    // One glyph scale for every run with glyphs
    std::optional<std::pair<qreal, qreal>> glyphScale;
    bool mixedGlyphScale = false;
    bool anyGlyphScale = false;
    QString glyphs;
    for (const auto &run : text->runs()) {
        if (qAbs(run.horizontalScale - 1.0) > 0.001 || qAbs(run.verticalScale - 1.0) > 0.001)
            anyGlyphScale = true;
        if (run.text.trimmed().isEmpty())
            continue;
        glyphs += run.text;
        const std::pair<qreal, qreal> s { run.horizontalScale > 0 ? run.horizontalScale : 1.0,
                                          run.verticalScale > 0 ? run.verticalScale : 1.0 };
        if (!glyphScale)
            glyphScale = s;
        else if (qAbs(glyphScale->first - s.first) > 0.001 || qAbs(glyphScale->second - s.second) > 0.001)
            mixedGlyphScale = true;
    }

    const bool transformable = text->textType() == QPsdTextLayerItem::TextType::PointText
        && text->orientation() == Qt::Horizontal && !text->isWarped() && text->textPath().isEmpty();
    if (!transformable) {
        r.rotationOmitted = rotated;
        r.transformOmitted = !rotated && linear;
        r.glyphScaleOmitted = anyGlyphScale;
        return r;
    }

    if (linear) {
        const qreal along = std::hypot(t.m11(), t.m12());
        const qreal across = std::hypot(t.m21(), t.m22());
        if (along > 0 && across > 0) {
            r.rotation = angle;
            r.scaleX = along / across;
            // Skew (axes not perpendicular) or mirror has no LVGL style
            const qreal det = t.m11() * t.m22() - t.m12() * t.m21();
            if (qAbs(t.m11() * t.m21() + t.m12() * t.m22()) > 0.001 * along * across || det < 0)
                r.transformOmitted = true;
        } else {
            r.transformOmitted = true;
        }
    }
    if (mixedGlyphScale) {
        r.glyphScaleOmitted = true;
    } else if (glyphScale) {
        r.scaleX *= glyphScale->first;
        // Vertical glyph scale leaves Photoshop's line advance alone, but
        // LVGL would scale it: only one line takes it
        if (qAbs(glyphScale->second - 1.0) > 0.001) {
            if (glyphs.trimmed().contains(u'\n') || glyphs.trimmed().contains(QChar(0x2029)))
                r.glyphScaleOmitted = true;
            else
                r.scaleY = glyphScale->second;
        }
    }
    r.drawn = qAbs(r.rotation) > 0.01 || qRound(r.scaleX * 256) != 256 || qRound(r.scaleY * 256) != 256;
    return r;
}

// Photoshop's Warp Text drawn as one label per glyph (the generated
// <base>_warp_text helper, saveSource): every glyph is placed where the warp
// puts its centre and turned and scaled by the warp there. The bending and
// shearing inside a glyph stay left out, so "text warp" stays reported. It
// draws the vertical distortion, whose geometry is unknown, and every warp
// where the font file cannot be loaded (built-in Montserrat) or the host's
// heap is too small for the mesh; with the file, the other warps are drawn
// through the warp itself (lvglWarpMesh).
// The style numbers are those of the helper's switch. The geometry was fitted
// on the Photoshop composites of psd-zoo text_warp/ (bend 50 and -50, arc 30
// with a horizontal or a vertical distortion of 50); the box is the text's
// bounds() (advance width, ascent to descent).
struct LvglTextWarp
{
    int style = 0;
    qreal bend = 0;        // -1 .. 1
    qreal horizontal = 0;  // horizontal distortion, -1 .. 1
    qreal vertical = 0;    // vertical distortion, -1 .. 1
};

// The warp when it is one the helper draws: one line of point text in one run,
// horizontal, warped along the horizontal axis, without transform, glyph
// scale, baseline shift or blend mode. Anything else keeps the single label.
std::optional<LvglTextWarp> lvglTextWarp(const QPsdTextLayerItem *text)
{
    if (!text->isWarped() || text->orientation() != Qt::Horizontal
        || text->textType() != QPsdTextLayerItem::TextType::PointText || !text->textPath().isEmpty()
        || !lvglIsPlainBlend(text->record().blendMode()))
        return std::nullopt;
    const auto tysh = text->record().additionalLayerInformation().value("TySh").value<QPsdTypeToolObjectSetting>();
    const auto data = tysh.warpData().data();
    // warpArch and warpNone have no measured geometry
    static const QHash<QByteArray, int> styles = {
        { "warpArc", 1 }, { "warpArcLower", 2 }, { "warpArcUpper", 3 }, { "warpBulge", 4 },
        { "warpShellLower", 5 }, { "warpShellUpper", 6 }, { "warpFlag", 7 }, { "warpWave", 8 },
        { "warpFish", 9 }, { "warpRise", 10 }, { "warpFisheye", 11 }, { "warpInflate", 12 },
        { "warpSqueeze", 13 }, { "warpTwist", 14 },
    };
    const auto style = styles.constFind(data.value("warpStyle").value<QPsdEnum>().value());
    if (style == styles.cend())
        return std::nullopt;
    if (data.contains("warpRotate") && data.value("warpRotate").value<QPsdEnum>().value() != "Hrzn")
        return std::nullopt;
    const QTransform t = text->transform();
    if (qAbs(t.m12()) > 0.001 || qAbs(t.m21()) > 0.001
        || qAbs(t.m11() - 1.0) > 0.001 || qAbs(t.m22() - 1.0) > 0.001)
        return std::nullopt;
    const auto runs = text->runs();
    if (runs.size() != 1)
        return std::nullopt;
    const auto &run = runs.first();
    if (qAbs(run.baselineShift) > 0.001 || qAbs(run.horizontalScale - 1.0) > 0.001
        || qAbs(run.verticalScale - 1.0) > 0.001)
        return std::nullopt;
    const QString all = run.text.trimmed();
    if (all.isEmpty() || all.contains(u'\n') || all.contains(u'\r') || all.contains(QChar(0x2029)))
        return std::nullopt;
    const QRectF box = text->bounds();
    if (box.width() < 1 || box.height() < 1)
        return std::nullopt;

    LvglTextWarp warp;
    warp.style = style.value();
    warp.bend = std::clamp(data.value("warpValue").toDouble() / 100.0, -1.0, 1.0);
    warp.horizontal = std::clamp(data.value("warpPerspective").toDouble() / 100.0, -1.0, 1.0);
    warp.vertical = std::clamp(data.value("warpPerspectiveOther").toDouble() / 100.0, -1.0, 1.0);
    return warp;
}

// The warp when its text is drawn through the warp itself (the generated
// <base>_warp_mesh helper, saveSource): a text lvglTextWarp takes, whose
// geometry QPsdTextWarp has (its control points, fitted to the Photoshop
// composites of psd-zoo text_warp/; not the vertical distortion) and whose
// glyphs are plain ones of a font file: the helper reads them from the file,
// without a line under or through them, faux bold or faux italic. Whether the
// helper draws the line (the label, the font file and its letters) is
// QPsdExporterLvglPlugin::warpMeshDrawn's to check.
std::optional<QPsdTextWarp> lvglWarpMesh(const QPsdTextLayerItem *text)
{
    if (!lvglTextWarp(text))
        return std::nullopt;
    const QPsdTextWarp warp = text->textWarp();
    if (!warp.isSupported())
        return std::nullopt;
    const auto runs = text->runs();
    const auto &run = runs.first();
    if (run.underline || run.strikethrough || run.fauxBold || run.fauxItalic)
        return std::nullopt;
    return warp;
}

// The warps whose mesh was measured against a Photoshop composite (psd-zoo
// text_warp/): every style at bend 50, Arc also at -50 and, with or without
// a horizontal distortion of 50, at 30. Only those are drawn as Photoshop
// draws them for sure; every other bend follows the same formula unmeasured
// and stays reported.
bool lvglWarpMeasured(const QPsdTextWarp &warp)
{
    const auto is = [](qreal value, qreal expected) { return qAbs(value - expected) < 0.01; };
    if (!warp.isSupported() || !is(warp.verticalDistortion(), 0))
        return false;
    const bool arc = warp.style() == QPsdTextWarp::Style::Arc;
    if (is(warp.horizontalDistortion(), 0))
        return is(warp.bend(), 50) || (arc && (is(warp.bend(), -50) || is(warp.bend(), 30)));
    return arc && is(warp.bend(), 30) && is(warp.horizontalDistortion(), 50);
}

// Photoshop's name of an adjustment layer kind (additional layer information key)
QString lvglAdjustmentName(const QByteArray &key)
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

// An adjustment layer as a stack of LVGL blend-mode overlays (see
// QPsdExporterLvglPlugin::outputAdjustment). Each channel is fitted, jointly
// over the colours the overlays are drawn on, to the integer arithmetic
// LVGL's software blend does for the stack MULTIPLY m -> DIFFERENCE d1 ->
// DIFFERENCE d2 -> ADDITIVE b (b > 0) or SUBTRACTIVE -b (b < 0):
// y = clamp(||((x * m) >> 8) - d1| - d2| + b), with no MULTIPLY object at all
// when no channel needs one and no second DIFFERENCE object when no channel
// needs one (a difference of 0 leaves a channel unchanged).
struct LvglAdjustmentFit {
    bool multiply = false;            // a MULTIPLY object is drawn
    std::array<int, 3> mul { 255, 255, 255 };
    std::array<int, 3> diff { 0, 0, 0 };
    std::array<int, 3> diff2 { 0, 0, 0 };
    std::array<int, 3> add { 0, 0, 0 }; // signed: ADDITIVE b or SUBTRACTIVE -b
    int maxError = 0;                 // worst channel error over the covered samples
    double error = 0;                 // weighted summed squared error
    double identityError = 0;         // weighted summed squared error of drawing nothing
};

// The adjustment kinds whose effect on the covered colours the stack is
// fitted to; qtpsd's adjustment model (QtPsdGui::applyAdjustmentToImage)
// gives their result. clrd looks at neighbours, so it is fitted on the
// composite of the covered layers (outputAdjustment).
inline bool lvglAdjustmentIsFitted(const QByteArray &key)
{
    static const QByteArrayList keys = {
        "brit", "levl", "curv", "expA", "nvrt", "thrs", "post", "blwh", "grdm", "hue2",
        "selc", "phfl", "blnc", "vibA", "mixr", "clrL", "clrd",
    };
    return keys.contains(key);
}

struct LvglChannelFit {
    int mul = 256; // 256: no multiply
    int diff = 0;
    int diff2 = 0;
    int add = 0;
    double error = std::numeric_limits<double>::max();
    int maxError = 0;
};

inline int lvglStackValue(int x, int mul, int diff, int diff2, int add)
{
    int y = mul > 255 ? x : (x * mul) >> 8;
    y = qAbs(qAbs(y - diff) - diff2);
    return add >= 0 ? qMin(255, y + add) : qMax(0, y + add);
}

// What a channel fit is fitted to: per input value x, the summed weight W of
// the samples with that input, their weighted output sum S and squared sum
// Q (so drawing v costs W v^2 - 2 v S + Q), and the range of the outputs of
// the covered samples (low > high: no covered sample has input x)
struct LvglChannelSamples {
    std::array<double, 256> weight {};
    std::array<double, 256> sum {};
    std::array<double, 256> squares {};
    std::array<int, 256> low;
    std::array<int, 256> high;
    LvglChannelSamples() { low.fill(256); high.fill(-1); }
    void add(int x, int y, double w, bool covered)
    {
        weight[x] += w;
        sum[x] += w * y;
        squares[x] += w * y * y;
        if (covered) {
            low[x] = qMin(low[x], y);
            high[x] = qMax(high[x], y);
        }
    }
    bool operator==(const LvglChannelSamples &o) const
    {
        return weight == o.weight && sum == o.sum && squares == o.squares && low == o.low && high == o.high;
    }
};

// fixedMul < 0: the multiply is searched as well (256 = none)
LvglChannelFit lvglFitChannel(const LvglChannelSamples &samples, int fixedMul)
{
    LvglChannelFit best;
    std::array<int, 256> inputs;
    int count = 0;
    double weightSum = 0;
    for (int x = 0; x < 256; ++x) {
        if (samples.weight[x] > 0) {
            inputs[count++] = x;
            weightSum += samples.weight[x];
        }
    }
    if (count == 0)
        return best;
    std::array<int, 256> y;
    const auto evaluate = [&](int mul, int diff, int diff2) {
        double residual = 0;
        for (int i = 0; i < count; ++i) {
            const int x = inputs[i];
            y[x] = qAbs(qAbs((mul > 255 ? x : (x * mul) >> 8) - diff) - diff2);
            residual += samples.sum[x] - samples.weight[x] * y[x];
        }
        const int center = qBound(-255, int(std::lround(residual / weightSum)), 255);
        for (int add = qMax(-255, center - 4); add <= qMin(255, center + 4); ++add) {
            // Each term is the weighted squared error at x, never negative
            double error = 0;
            for (int i = 0; i < count && error < best.error; ++i) {
                const int x = inputs[i];
                const int v = add >= 0 ? qMin(255, y[x] + add) : qMax(0, y[x] + add);
                error += qMax(0.0, samples.weight[x] * v * v - 2.0 * v * samples.sum[x] + samples.squares[x]);
            }
            // Prefer the fewest objects on ties: no multiply, no difference
            if (error < best.error - 1e-6) {
                best.mul = mul;
                best.diff = diff;
                best.diff2 = diff2;
                best.add = add;
                best.error = error;
            }
        }
    };
    const auto search = [&](int mulFrom, int mulTo, int mulStep, int diffFrom, int diffTo, int diffStep,
                            int diff2From, int diff2To, int diff2Step) {
        for (int mul = mulFrom; mul <= mulTo; mul += mulStep) {
            for (int diff = diffFrom; diff <= diffTo; diff += diffStep) {
                for (int diff2 = diff2From; diff2 <= diff2To; diff2 += diff2Step)
                    evaluate(mul, diff, diff2);
            }
        }
    };
    const auto refine = [&](int radius, bool withDiff2) {
        const int m = best.mul;
        const int d = best.diff;
        const int d2 = best.diff2;
        const int mulFrom = m > 255 ? 256 : qMax(0, m - radius);
        const int mulTo = m > 255 ? 256 : qMin(255, m + radius);
        search(mulFrom, mulTo, 1, qMax(0, d - radius), qMin(255, d + radius), 1,
               withDiff2 ? qMax(0, d2 - radius) : 0, withDiff2 ? qMin(255, d2 + radius) : 0, 1);
    };
    const auto worst = [&](const LvglChannelFit &f) {
        int e = 0;
        for (int x = 0; x < 256; ++x) {
            if (samples.low[x] > samples.high[x])
                continue;
            const int v = lvglStackValue(x, f.mul, f.diff, f.diff2, f.add);
            e = qMax(e, qMax(qAbs(v - samples.low[x]), qAbs(v - samples.high[x])));
        }
        return e;
    };
    if (fixedMul >= 0) {
        search(fixedMul, fixedMul, 1, 0, 255, 1, 0, 0, 1);
    } else {
        // No multiply, then a coarse grid refined around its best point
        search(256, 256, 1, 0, 255, 1, 0, 0, 1);
        search(0, 255, 3, 0, 255, 3, 0, 0, 1);
        if (best.mul <= 255)
            refine(3, false);
    }
    best.maxError = worst(best);
    // A second DIFFERENCE only where one leaves real error: a coarse grid
    // over all three, refined around its best point
    if (best.maxError > 1) {
        const LvglChannelFit single = best;
        if (fixedMul >= 0)
            search(fixedMul, fixedMul, 1, 0, 255, 4, 4, 255, 4);
        else
            search(0, 256, 8, 0, 255, 8, 8, 255, 8);
        if (best.diff2 > 0) {
            refine(4, true);
            refine(1, true);
        }
        best.maxError = worst(best);
        if (best.diff2 > 0 && best.error >= single.error - 1e-6)
            best = single;
    }
    return best;
}

// samples: per channel, the covered colours with their target outputs
std::optional<LvglAdjustmentFit> lvglFitAdjustment(const std::array<LvglChannelSamples, 3> &samples)
{
    std::array<LvglChannelFit, 3> channels;
    const bool neutral = samples[0] == samples[1] && samples[1] == samples[2];
    const auto fitAll = [&](int fixedMul, bool onlyUnmultiplied) {
        for (int c = 0; c < 3; ++c) {
            if (onlyUnmultiplied && channels[c].mul <= 255)
                continue;
            // A neutral fit is fitted once and used for all three channels
            if (neutral && c > 0)
                channels[c] = channels[0];
            else
                channels[c] = lvglFitChannel(samples[c], fixedMul);
        }
    };
    fitAll(-1, false);
    if (channels[0].error == std::numeric_limits<double>::max())
        return std::nullopt;
    // One MULTIPLY object serves all channels: a channel that needs none is
    // multiplied by 255 there, (x * 255) >> 8, and refitted with it
    bool multiply = false;
    for (int c = 0; c < 3; ++c)
        multiply |= channels[c].mul <= 255;
    if (multiply)
        fitAll(255, true);
    LvglAdjustmentFit fit;
    fit.multiply = multiply;
    for (int c = 0; c < 3; ++c) {
        fit.mul[c] = qMin(255, channels[c].mul);
        fit.diff[c] = channels[c].diff;
        fit.diff2[c] = channels[c].diff2;
        fit.add[c] = channels[c].add;
        fit.error += channels[c].error;
        fit.maxError = qMax(fit.maxError, channels[c].maxError);
        for (int x = 0; x < 256; ++x) {
            fit.identityError += samples[c].weight[x] * x * x - 2.0 * x * samples[c].sum[x]
                + samples[c].squares[x];
        }
    }
    return fit;
}

// A covered colour, its target under the adjustment and its weight
struct LvglColourSample {
    QRgb in;
    QRgb out;
    double weight;
};

// The weighted squared error of fit against the per-channel samples
double lvglStackError(const std::array<LvglChannelSamples, 3> &samples, const LvglAdjustmentFit &fit)
{
    double error = 0;
    for (int c = 0; c < 3; ++c) {
        const int mul = fit.multiply ? fit.mul[c] : 256;
        for (int x = 0; x < 256; ++x) {
            const int v = lvglStackValue(x, mul, fit.diff[c], fit.diff2[c], fit.add[c]);
            error += qMax(0.0, samples[c].weight[x] * v * v - 2.0 * v * samples[c].sum[x] + samples[c].squares[x]);
        }
    }
    return error;
}

// The objects of a fitted stack, bottom to top: an LVGL blend mode and the
// colour of a plain rectangle drawn with it, each left out where it changes
// nothing
struct LvglStackStep {
    QString mode;
    std::array<int, 3> color;
};

QList<LvglStackStep> lvglStackSteps(const LvglAdjustmentFit &fit)
{
    QList<LvglStackStep> steps;
    const auto any = [](const std::array<int, 3> &v, auto pred) {
        return std::any_of(v.cbegin(), v.cend(), pred);
    };
    if (fit.multiply)
        steps.append({ u"LV_BLEND_MODE_MULTIPLY"_s, fit.mul });
    if (any(fit.diff, [](int v) { return v != 0; }))
        steps.append({ u"LV_BLEND_MODE_DIFFERENCE"_s, fit.diff });
    if (any(fit.diff2, [](int v) { return v != 0; }))
        steps.append({ u"LV_BLEND_MODE_DIFFERENCE"_s, fit.diff2 });
    if (any(fit.add, [](int v) { return v > 0; })) {
        LvglStackStep s { u"LV_BLEND_MODE_ADDITIVE"_s, {} };
        for (int c = 0; c < 3; ++c)
            s.color[c] = qMax(0, fit.add[c]);
        steps.append(s);
    }
    if (any(fit.add, [](int v) { return v < 0; })) {
        LvglStackStep s { u"LV_BLEND_MODE_SUBTRACTIVE"_s, {} };
        for (int c = 0; c < 3; ++c)
            s.color[c] = qMax(0, -fit.add[c]);
        steps.append(s);
    }
    return steps;
}

// How different two colours look: an HSV distance in which a brightness gap
// counts on its own, 0 below 0.08 (invisible) rising to 1 at 0.30
double lvglColourDistance(QRgb a, QRgb b)
{
    const auto hsv = [](QRgb p) {
        const double r = qRed(p) / 255.0;
        const double g = qGreen(p) / 255.0;
        const double bl = qBlue(p) / 255.0;
        const double max = qMax(r, qMax(g, bl));
        const double span = max - qMin(r, qMin(g, bl));
        double h = 0;
        if (span > 0) {
            if (max == r)
                h = 60.0 * std::fmod((g - bl) / span, 6.0);
            else if (max == g)
                h = 60.0 * ((bl - r) / span + 2.0);
            else
                h = 60.0 * ((r - g) / span + 4.0);
        }
        if (h < 0)
            h += 360.0;
        return std::array<double, 3> { h, max > 0 ? span / max : 0.0, max };
    };
    const auto p = hsv(a);
    const auto q = hsv(b);
    double hue = qAbs(p[0] - q[0]);
    if (hue > 180.0)
        hue = 360.0 - hue;
    const double value = qAbs(p[2] - q[2]);
    const double d = qMax(hue / 180.0 * 0.3 + qAbs(p[1] - q[1]) * 0.3 + value * 0.4, value);
    return qBound(0.0, (d - 0.08) / 0.22, 1.0);
}

// The weighted perceptual distance of the stack's colours (none: drawing
// nothing) from the targets over the covered colours
double lvglAdjustmentCost(const QList<LvglColourSample> &colours, const std::optional<LvglAdjustmentFit> &fit)
{
    double cost = 0;
    for (const LvglColourSample &s : colours) {
        QRgb drawn = s.in;
        if (fit) {
            std::array<int, 3> v;
            const std::array<int, 3> x { qRed(s.in), qGreen(s.in), qBlue(s.in) };
            for (int c = 0; c < 3; ++c)
                v[c] = lvglStackValue(x[c], fit->multiply ? fit->mul[c] : 256, fit->diff[c], fit->diff2[c], fit->add[c]);
            drawn = qRgb(v[0], v[1], v[2]);
        }
        cost += s.weight * lvglColourDistance(drawn, s.out);
    }
    return cost;
}

} // namespace

// LVGL 9.4 keeps the row stride of an image or a draw buffer in 16 bits: an
// ARGB8888 one wider than this renders wrongly on any display
static constexpr int lvglMaxImageWidth = 16383;

// Generates plain C code against the MIT-licensed LVGL C API.
// The LVGL XML format is intentionally not used: since LVGL 9.5 the XML
// engine is a commercial component and the XML specification's license
// prohibits third-party tools from writing it.
class QPsdExporterLvglPlugin : public QPsdExporterPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdExporterFactoryInterface" FILE "lvgl.json")
public:
    int priority() const override { return 50; }
    QIcon icon() const override {
        return QIcon(":/lvgl/lvgl.png");
    }
    QString name() const override {
        return tr("&LVGL");
    }
    ExportType exportType() const override { return QPsdExporterPlugin::Directory; }

    bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const override;

private:
    struct Element {
        QString type;
        QString id;
        QMap<QString, QString> attributes;
        QList<Element> children;
        // An "lv_canvas" (outputVectorPath): the lines that draw the shape's
        // path with lv_draw_vector ("$obj" is the canvas), and the styles of
        // the plain lv_obj that stands in without LV_USE_VECTOR_GRAPHIC
        QStringList vector;
        QMap<QString, QString> fallback;
        QString note; // a comment before the object in the generated code
    };

    mutable QList<QPair<QString, QString>> exportedImages; // name, filename

    using GradientStop = LvglGradientStop;
    struct GradientDef {
        QString name;
        enum Type { Linear, Radial, Conical } type = Linear;
        // Linear: (p1x,p1y)-(p2x,p2y) start/end points
        // Radial: (p1x,p1y) center, (p2x,p2y) point on the end circle
        // Conical: (p1x,p1y) center, p2x start angle, p2y end angle (degrees)
        int p1x = 0, p1y = 0, p2x = 0, p2y = 0;
        QList<GradientStop> stops;
        bool reflect = false; // LV_GRAD_EXTEND_REFLECT instead of PAD
    };
    mutable QList<GradientDef> exportedGradients;
    mutable int gradientCounter = 0;

    using ExportData = QList<QPair<QString, QString>>; // id, type for API props

    bool traverseTree(const QModelIndex &index, Element *parent, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload = std::nullopt) const;
    // The children of parentIndex, bottom to top; a clipping base whose
    // coverage is its box gets a clipping container (see the definition)
    bool traverseChildren(const QModelIndex &parentIndex, Element *parent, ExportData *exports) const;
    bool clipsToBox(const QModelIndex &baseIndex, const Element &base) const;
    // The layers clipped to the one at baseIndex, nearest first; empty when
    // they are adjustment layers only
    QModelIndexList clippedLayers(const QModelIndex &baseIndex) const;
    // Whether the layer at index is limited by a clipping base or a mask, its
    // own or a group's, that is not drawn
    bool hasOmittedClip(const QModelIndex &index) const;
    // Clipped layers drawn inside the clipping container of their base
    mutable QSet<const QPsdAbstractLayerItem *> clippedNatively;

    bool outputRect(const QRect &rect, Element *element) const;
    bool outputBase(const QModelIndex &index, Element *element, QRect rectBounds = {}) const;
    bool outputFolder(const QModelIndex &folderIndex, Element *element, ExportData *exports) const;
    void outputGroup(const QModelIndex &folderIndex, const QPsdExporterTreeItemModel::ExportHint &hint,
                     Element *element, ExportData *exports, QRect *groupRect = nullptr) const;
    // The LVGL blend mode emitted for the layer or group at index: its
    // native form (lvglBlendForm), None where the blend changes nothing
    struct BlendForm;
    BlendForm nativeBlendMode(const QModelIndex &index) const;
    // Appends element, the finished layer or group at index, to parent
    // drawn with the multi-pass form of its blend mode. False, leaving
    // parent untouched, when that form does not apply to the element.
    // form: drawn instead of the layer's own form
    bool appendBlendRecipe(const QModelIndex &index, const Element &element, Element *parent,
                           const BlendForm *form = nullptr) const;
    // What parent already holds, the backdrop of the layer at index, copied
    // without ids and moved by -offset; nullopt when parent does not hold
    // exactly that backdrop or a copy would draw differently (see the definition)
    std::optional<QList<Element>> backdropCopy(const QModelIndex &index, const Element &parent,
                                               const QPoint &offset) const;
    // The layers beneath the layer at index composited in qtpsd's model at
    // box (canvas coordinates); null unless they are all opaque Normal layers
    // and cover box entirely
    QImage backdropComposite(const QModelIndex &index, const QRect &box) const;
    // R2: a single-colour box-shaped layer whose blend mode is not drawn
    // otherwise as blend-mode rectangles fitted on the colours beneath it
    bool appendBlendFit(const QModelIndex &index, const Element &element, Element *parent) const;
    // Draws the finished, opaque box of a Dissolve layer as opaque dots
    // through a mask filled at run time (see the definition)
    void outputDissolve(const QModelIndex &index, Element *element) const;
    mutable bool usesDissolve = false; // the <base>_dissolve helper is emitted (saveSource)
    mutable bool usesSatin = false; // the <base>_satin helper is emitted (saveSource)
    // "blend mode <mode>" ("group blend mode <mode>") of item
    void reportBlendOmission(const QPsdAbstractLayerItem *item, QPsdBlend::Mode mode) const;
    // The blend mode of item, whose multi-pass form was not drawn; one only
    // drawn as the nearest native form is already reported (reportOmissions)
    void reportBlendRecipeOmission(const QPsdAbstractLayerItem *item, const BlendForm &form) const;
    bool outputText(const QModelIndex &textIndex, Element *element) const;
    // The label or span group of the given runs of the text layer. baselines:
    // the base line of each line before wrapping, canvas y, without the runs'
    // baseline shift
    bool outputTextRuns(const QModelIndex &textIndex, const QList<QPsdTextLayerItem::Run> &runs, Element *element,
                        QList<int> *baselines = nullptr) const;
    // List paragraphs: one label or span group per indent, and the markers
    bool outputTextParts(const QModelIndex &textIndex, const LvglListLayout &list, Element *element) const;
    // Whether outputListMarker can draw the marker of the list item at run
    bool listMarkerDrawn(const QPsdTextLayerItem *text, qsizetype run) const;
    // The marker of a list item run as a native object: x is where its column
    // starts, baseline the base line of its line, canvas coordinates
    Element outputListMarker(const QModelIndex &textIndex, const QPsdTextLayerItem::Run &run, qreal x,
                             qreal column, int baseline) const;
    // Whether the runs need an lv_spangroup, else they are one lv_label
    bool runsNeedSpans(const QPsdTextLayerItem *text, const QList<QPsdTextLayerItem::Run> &runs) const;
    // Changes a run's color to the one its glyphs are painted with (the Normal
    // color overlay over them) and returns their opacity, 0 to 1
    qreal glyphPaint(const QPsdTextLayerItem *text, QColor *color) const;
    // Text whose runs differ in size, color, letter space or decoration:
    // an lv_spangroup with one span (child "lv_span") per run
    void outputTextSpans(const QModelIndex &textIndex, const QList<QPsdTextLayerItem::Run> &runs,
                         const QRect &rect, Element *element, QList<int> *baselines) const;
    // How far the slant of faux italic reaches out of the text's lines, px: to
    // the left below the base line, to the right above it; 0 when none is drawn
    struct SlantRoom {
        int left = 0;
        int right = 0;
    };
    SlantRoom slantRoom(const QList<QPsdTextLayerItem::Run> &runs) const;
    // Shows what the slant draws beside the box of an lv_spangroup
    void addSlantRoom(const QPsdTextLayerItem *text, const QList<QPsdTextLayerItem::Run> &runs,
                      Element *element) const;
    // A box that shows nothing but its children, and those only inside it
    void outputPlainBox(const QRect &rect, Element *element) const;
    mutable bool usesSpans = false; // LV_USE_SPAN is needed (saveHeader)
    mutable bool usesWarpText = false; // the <base>_warp_text helper is emitted (saveSource)
    mutable bool usesWarpMesh = false; // the <base>_warp_mesh helper is emitted (saveSource)
    mutable bool usesPlaceMarker = false; // the <base>_place_marker helper is emitted (saveSource)
    mutable QString sourceBaseName; // baseName of the source being written (saveSource)
    bool outputShape(const QModelIndex &shapeIndex, Element *element) const;
    // A custom path or an ellipse as an lv_canvas drawn with lv_draw_vector
    void outputVectorPath(const QPsdShapeLayerItem *shape, const QGradient *gradient, bool hasFill,
                          bool hasPen, bool isEllipse, Element *element) const;
    mutable bool usesVector = false; // LV_USE_VECTOR_GRAPHIC draws path shapes (saveHeader)
    bool outputImage(const QModelIndex &imageIndex, Element *element) const;
    // An image too wide for one LVGL image as several lv_image tiles; false,
    // leaving element untouched, when it is not split (see the definition)
    bool outputImageTiles(const QModelIndex &imageIndex, const QPsdImageLayerItem *image, Element *element) const;
    bool appendImageTiles(const QString &fileName, const QImage &whole, Element *element, Element tile = {}) const;
    bool outputShapeImage(const QPsdShapeLayerItem *shape, const QModelIndex &index, Element *element) const;
    bool outputSoftVectorMask(const QModelIndex &index, Element *element) const;
    // The density and the feather of a flat shape's vector mask, composed
    // around element (see the definitions)
    bool outputMaskDensity(const QModelIndex &index, Element *element) const;
    void outputMaskFeather(const QModelIndex &index, Element *element) const;
    // A box-shaped layer mask or a hard vector mask of the layer at index
    // as a clipping parent of element (see the definition)
    void outputNativeMasks(const QModelIndex &index, Element *element) const;
    // What the output functions drew of the current layer's attributes,
    // reset by traverseTree() for every layer it emits
    struct Drawn {
        bool layerImage = false;   // saveLayerImage wrote the layer's own pixels as an image
        bool colorOverlay = false; // the color overlay as recolor, text color or a flat shape's bg_color
        // The one color of a flat layer with its color overlay, as long as
        // nothing else is painted on it (flatColorOverlay)
        std::optional<QColor> flatColor;
        bool stroke = false;       // the stroke effect as a border, outline or bg_grad container (wrapBorder, outputStrokeEffect)
        bool softVectorMask = false; // outputSoftVectorMask drew the vector mask
        bool layerMask = false;    // outputNativeMasks clipped to the layer mask
        bool vectorMask = false;   // outputNativeMasks clipped to the vector mask
        bool gradientOverlay = false; // outputShape drew the gradient overlay as bg_grad or reported it, or outputPixelGradientOverlay drew it
        bool dropShadow = false;   // the drop shadow as the lv_obj box shadow (outputBoxShadow)
        bool outerGlow = false;    // the outer glow as the lv_obj box shadow (outputBoxShadow)
        bool shadowBox = false;    // the layer's alpha is its box: outputBoxShadow ran on it
        bool innerShadow = false;  // the inner shadow as strip children (outputInnerEffects)
        bool innerGlow = false;    // the inner glow as strip or inset children (outputInnerEffects)
        bool satin = false;        // the inverted satin as a masked child (outputInnerEffects)
        bool bevel = false;        // the whole bevel and emboss as strip children (outputInnerEffects)
        bool patternOverlay = false; // the pattern overlay as a tiled child (outputPatternOverlay)
    };
    mutable Drawn drawn;
    // The first enabled inner shadow, the inner glow and the inverted satin
    // of a layer whose alpha is its opaque, square-cornered box, as children
    // of element that cast LVGL box shadows into it
    void outputInnerEffects(const QPsdAbstractLayerItem *item, Element *element) const;
    // The bevel's four edges as gradient strips in a w x h box
    QList<Element> bevelStrips(const QPsdAbstractLayerItem *item, const LvglBevel &bevel, int w, int h) const;
    // The gradient overlay of an opaque, unmasked pixel layer as a child of
    // its lv_image with bg_grad (see the definition); null when it is not
    // drawn, saveLayerImage then reporting it
    struct PixelGradientOverlay {
        const QGradient *gradient = nullptr;
        int opa = 255;
        QString blendMode; // an LVGL blend mode, empty for Normal
    };
    PixelGradientOverlay pixelGradientOverlay(const QPsdImageLayerItem *image) const;
    void outputPixelGradientOverlay(const QPsdImageLayerItem *image, const PixelGradientOverlay &overlay,
                                    Element *element) const;
    // The pattern overlay of a layer whose alpha is its opaque box, as a
    // tiled child of element (see the definition)
    void outputPatternOverlay(const QPsdAbstractLayerItem *item, Element *element) const;
    // Whether the stroke effect drawn on item needs the place of the pattern
    // overlay's child (see the definition)
    bool strokeConflictsWithPatternOverlay(const QPsdAbstractLayerItem *item) const;
    // The first enabled drop shadow, else the outer glow, of a box-shaped
    // shape layer as LVGL's box shadow (style_shadow_*)
    void outputBoxShadow(const QPsdAbstractLayerItem *item, Element *element) const;
    // The shadows a layer casts as objects of their own behind it: the drop
    // shadow of a text, and the drop shadow and outer glow of a box
    void outputShadowObjects(const QModelIndex &index, Element *element) const;
    bool textShadowObjects(const QPsdTextLayerItem *text, const Element &element, QList<Element> *behind) const;
    bool splitBoxShadows(const QModelIndex &index, Element *element, QList<Element> *behind) const;
    // The same for an opaque, unmasked pixel layer (see the definition)
    void outputPixelBoxShadow(const QModelIndex &index, const QPsdImageLayerItem *image, Element *element) const;
    // The single gradient overlay of a shape layer drawn as an lv_obj when
    // its bg_grad gives Photoshop's result; null otherwise, the overlay then
    // reported
    const QGradient *gradientOverlay(const QPsdShapeLayerItem *shape, const QGradient *fillGradient,
                                     bool hasFill, bool hasPen) const;
    void reportOmissions(const QModelIndex &index) const;
    // A Native Button that shows its image source instead of its own layer
    void reportButtonLayerOmissions(const QModelIndex &index) const;
    void reportTextOmissions(const QPsdTextLayerItem *text, const LvglListLayout &list) const;
    // Rotation and scale of a finished point text element (lvglTextTransform)
    void applyTextTransform(const QPsdTextLayerItem *text, Element *element) const;
    // Sets drawn.flatColor for a layer whose visible pixels have the one
    // opaque color base (see the definition); true when that includes its
    // color overlay
    bool flatColorOverlay(const QPsdAbstractLayerItem *item, const QColor &base) const;
    // The same for a solid shape drawn as an lv_obj, in its style_bg_color
    void outputFlatShapeOverlay(const QPsdShapeLayerItem *shape, Element *element) const;
    // The color overlay of a layer image as LVGL's image recolor: a Normal
    // one, or one in another blend mode over a flat color
    void recolorImage(const QPsdAbstractLayerItem *item, Element *element) const;
    void wrapBorder(const QPsdBorder *border, Element *element) const;
    // The top-most stroke effect of a box-shaped shape layer (element is its
    // finished lv_obj): solid as border or outline, a linear gradient as a
    // bg_grad container around the shape; anything else stays reported
    void outputStrokeEffect(const QPsdAbstractLayerItem *item, Element *element) const;

    // An adjustment layer of a fitted kind (lvglAdjustmentIsFitted) as plain lv_obj rectangles
    // with LVGL blend modes, appended to parent after the layers it covers
    // (lvglFitAdjustment). Sets adjustmentExact when the stack gives the
    // adjustment's result exactly; otherwise it stays reported.
    void outputAdjustment(const QModelIndex &index, Element *parent) const;
    // Clarity/Dehaze as one radial MULTIPLY overlay per covered element (see
    // the definition)
    struct RadialOverlay {
        qsizetype child = 0;  // the covered element in the parent's children
        int radius = 1;       // px around the centre of its box
        QList<LvglGradientStop> stops;
    };
    struct RadialOverlays {
        QList<RadialOverlay> overlays; // bottom to top
        double cost = 0;      // as lvglAdjustmentCost
    };
    std::optional<RadialOverlays> radialAdjustment(const QModelIndex &index, const QModelIndexList &covered,
                                                   const QImage &before, const QImage &after, int step,
                                                   const Element &parent) const;
    void outputRadialAdjustment(const QPsdAbstractLayerItem *layer, const RadialOverlays &radial,
                                Element *parent) const;
    // The canvas area of what the adjustment at index changes: the visible
    // layers beneath it up to its nearest isolated group
    // withAdjustments: the adjustment layers drawn beneath (drawnAdjustments)
    // are listed as well
    QModelIndexList adjustmentCovered(const QModelIndex &index, bool withAdjustments = false) const;
    void visibleLayers(const QModelIndex &index, QModelIndexList *layers, bool withAdjustments = false) const;
    mutable bool adjustmentExact = false;
    // Adjustment layers outputAdjustment has drawn as overlays
    mutable QSet<const QPsdAbstractLayerItem *> drawnAdjustments;
    // Weight masks of adjustment overlays (LV_COLOR_FORMAT_L8 image data in
    // main_screen.c, an allowed adjustment weight image)
    struct AdjustmentMask {
        QString name;
        QImage weight; // Grayscale8
    };
    mutable QList<AdjustmentMask> exportedMasks;

    QString generateGradientName(const QString &layerName) const;
    GradientDef makeGradientDef(const QString &name, const QGradient *gradient) const;
    // A reflected gradient fill as one linear gradient from the centre to
    // one end over the half ramp, mirrored by LV_GRAD_EXTEND_REFLECT
    GradientDef reflectedGradientDef(const QString &name, const QPsdShapeLayerItem::FillGradient &fill) const;
    // A diamond gradient fill of a right angle as four quadrant lv_obj
    // children of el (box: el's canvas rect, inset: its border width), each
    // with the linear gradient of the L1 distance in its quadrant
    void outputDiamondQuadrants(const QPsdShapeLayerItem *shape, const QPsdShapeLayerItem::FillGradient &fill,
                                const QRect &box, int inset, Element *el) const;
    // The tile of a pattern and how it is laid out on the canvas
    struct PatternTile {
        QString id;
        qreal scale = 1;   // a fraction
        qreal angle = 0;   // degrees, counterclockwise
        QPointF origin = {}; // on the canvas
        qreal opacity = 1; // 0..1
    };
    // The tile, saved once per pattern id, as the tiled bg_image of an lv_obj
    // that covers content (canvas coordinates) and is placed relative to its
    // top left; the parent clips it. nullopt without the tile.
    std::optional<Element> patternTileChild(const PatternTile &pattern, const QRectF &content) const;
    // A pattern fill: the tile of the pattern, saved once per pattern id, as
    // the tiled bg_image of a child of el (box: el's canvas rect, inset: its
    // border width), scaled and rotated by the fill's scale and angle with
    // style transforms. False without the tile.
    bool outputPatternFill(const QPsdShapeLayerItem *shape, const QRect &box, int inset, Element *el) const;
    // A stroke along path (canvas coordinates) painted with a pattern
    struct PatternStroke {
        QPainterPath path;
        qreal width = 0;
        QPsdBorder::Position position = QPsdBorder::Center;
        QPen pen = {}; // its join, cap and miter limit
        PatternTile tile = {};
    };
    // Wraps element, a finished shape, in a container with the stroke over it
    // (see the definition). box is the container's rect on the canvas, empty
    // for the bounds of the shape and its stroke. False, leaving element as
    // it is, when the stroke cannot be drawn.
    bool wrapPatternStroke(const PatternStroke &stroke, const QRect &box, Element *element) const;
    // A linear stripes gradient fill of a right angle along el (box: its
    // canvas rect): the runs of one colour, [from, to) along the axis
    struct StripeRun {
        int from;
        int to;
        QRgb color;
    };
    struct StripeRuns : QList<StripeRun> {
        bool horizontal = true;
    };
    static StripeRuns stripeRuns(const QPsdShapeLayerItem *shape, const QPsdShapeLayerItem::FillGradient &fill,
                                 const QRect &box);
    // The runs, when more than LVGL's stops hold, as one solid lv_obj child
    // of el per run
    static void outputStripeBands(const StripeRuns &runs, const QRect &box, int inset, Element *el);
    // The parent of fill children: they sit in its content area, inside its
    // border (inset), which is drawn over them
    static void prepareFillChildren(Element *el, int inset);
    // One plain lv_obj fill child at q in the parent's box
    static Element fillChild(const QRect &q, int inset);

    // How LVGL draws a Photoshop blend mode. LVGL 9.4 blends with Normal,
    // Additive, Subtractive, Multiply and Difference; a Difference with
    // white inverts (1 - x), which gives the other forms as passes over the
    // layer's box (appendBlendRecipe).
    struct BlendForm {
        enum Recipe {
            None,        // no native form: drawn as Normal and reported
            Single,      // one LVGL blend mode on the layer itself (mode)
            Screen,      // F1: 1 - (1 - b)(1 - s): inverted backdrop multiplied by the inverted layer, inverted back
            LinearBurn,  // F2: b - (1 - s): the inverted layer subtracted
            HardLight,   // F3: b * min(2s, 1), then 1 - (1 - b)(1 - max(2s - 1, 0)), each a multiply between inversions
            LinearLight, // F4: b - (1 - s) + s: the inverted layer subtracted, the layer added
            Divide,      // F5: b + (1 - s): the inverted layer added
            // Over a copy of the backdrop (backdropCopy), for an opaque box
            // (clipsToBox):
            Overlay,     // R1: s * min(2b, 1), then 1 - (1 - x)(1 - max(2b - 1, 0)): F3 with b and s swapped
            Darken,      // R3: b - max(b - s, 0)
            Lighten,     // R3: b + max(s - b, 0)
        } recipe = None;
        QString mode;       // the LVGL blend mode of Single
        // false: the nearest native form, drawn and still reported as the
        // blend mode (it differs from Photoshop for some backdrops)
        bool exact = false;
    };
    // group: the form of a group's blend mode; the backdrop forms (R1, R3)
    // need an opaque box, which a group is not
    static BlendForm lvglBlendForm(QPsdBlend::Mode mode, bool group = false) {
        switch (mode) {
        case QPsdBlend::Mode::Multiply: return { BlendForm::Single, "LV_BLEND_MODE_MULTIPLY"_L1, true };
        case QPsdBlend::Mode::LinearDodge: return { BlendForm::Single, "LV_BLEND_MODE_ADDITIVE"_L1, true };
        case QPsdBlend::Mode::Subtract: return { BlendForm::Single, "LV_BLEND_MODE_SUBTRACTIVE"_L1, true };
        case QPsdBlend::Mode::Difference: return { BlendForm::Single, "LV_BLEND_MODE_DIFFERENCE"_L1, true };
        // b + s - 2bs; equal to |b - s| where b or s is 0 or 1
        case QPsdBlend::Mode::Exclusion: return { BlendForm::Single, "LV_BLEND_MODE_DIFFERENCE"_L1, false };
        // b / (1 - s); its linear sibling b + s
        case QPsdBlend::Mode::ColorDodge: return { BlendForm::Single, "LV_BLEND_MODE_ADDITIVE"_L1, false };
        case QPsdBlend::Mode::Screen: return { BlendForm::Screen, {}, true };
        // max(b, s); a group as Screen, which lightens likewise
        case QPsdBlend::Mode::Lighten:
            return group ? BlendForm { BlendForm::Screen, {}, false } : BlendForm { BlendForm::Lighten, {}, true };
        case QPsdBlend::Mode::Darken: return group ? BlendForm {} : BlendForm { BlendForm::Darken, {}, true };
        case QPsdBlend::Mode::Overlay: return group ? BlendForm {} : BlendForm { BlendForm::Overlay, {}, true };
        case QPsdBlend::Mode::LinearBurn: return { BlendForm::LinearBurn, {}, true };
        case QPsdBlend::Mode::HardLight: return { BlendForm::HardLight, {}, true };
        // the darken / lighten branches of Hard Light's multiply / screen
        case QPsdBlend::Mode::PinLight: return { BlendForm::HardLight, {}, false };
        // b + 2s - 1, clamped once by Photoshop but after each pass by LVGL
        case QPsdBlend::Mode::LinearLight: return { BlendForm::LinearLight, {}, false };
        // the burn / dodge branches of Linear Light's linear ones
        case QPsdBlend::Mode::VividLight: return { BlendForm::LinearLight, {}, false };
        // Linear Light thresholded; never further off than Normal
        case QPsdBlend::Mode::HardMix: return { BlendForm::LinearLight, {}, false };
        // b / s = Color Dodge with 1 - s; its linear sibling b + (1 - s)
        case QPsdBlend::Mode::Divide: return { BlendForm::Divide, {}, false };
        default: return {};
        }
    }

    bool saveHeader(const QString &baseName, const ExportData &exports) const;
    bool saveSource(const QString &baseName, const Element &root, const ExportData &exports, const QSize &targetSize) const;

    static QString escapeCString(const QString &text);
    static QString fontExpression(const QString &fontValue);
    // Built-in Montserrat fonts: even sizes 8..48 (tools/lvgl_capture/lv_conf.h)
    static constexpr int maxMontserratSize = 48;
    static int montserratSize(int pixelSize) { return qMax(8, (pixelSize + 1) / 2 * 2); }
    struct FontMetrics {
        int lineHeight; // lv_font_t::line_height
        int baseLine;   // where the glyphs stand, measured from the line's bottom (lv_font_t::base_line)
    };
    static FontMetrics montserratMetrics(int size);

    // A TTF/OTF file of the host for a run's font, drawn by LVGL's TinyTTF
    // (LV_USE_TINY_TTF) at the run's pixel size
    struct TtfFace {
        QString path;       // the file on the host; empty when none was found
        QString fileName;   // its name below fonts/ of the export
        bool weightMatches = false; // the file has the weight asked for
        bool slantMatches = false;  // the file has the slant asked for
        // hhea ascender, descender, lineGap and head unitsPerEm
        int ascent = 0, descent = 0, lineGap = 0, unitsPerEm = 0;
        // A color bitmap font (CBDT), which TinyTTF cannot draw but LVGL's
        // FreeType can (emojiFont): the pixel size of its first strike; the
        // ascent and descent are the strike's, in its pixels
        int strike = 0;
        bool isColor() const { return !path.isEmpty() && strike > 0; }
        bool isValid() const { return !path.isEmpty() && strike == 0; }
        FontMetrics metrics(int pixelSize) const;
    };
    mutable QHash<QString, TtfFace> ttfFaces; // by family, weight and slant; per export
    TtfFace ttfFace(const QFont &font) const;
    struct ExportedFont {
        QString variable;   // C variable of the lv_font_t pointer
        QString fileName;   // below fonts/
        int size = 0;       // px
    };
    mutable QList<ExportedFont> exportedFonts;
    // The warp and the exported font file of a text whose line the generated
    // <base>_warp_mesh draws; nothing for every other text. The one test of
    // outputText, which emits the call, and of reportTextOmissions, which
    // reports "text warp" for all it does not draw as Photoshop does.
    struct WarpMesh {
        QPsdTextWarp warp;
        ExportedFont font;
    };
    std::optional<WarpMesh> warpMeshDrawn(const QPsdTextLayerItem *text, const LvglListLayout &list) const;
    // What a run is drawn with: the style_text_font value and the metrics of
    // that font. The run's own TTF/OTF at its exact size when the host has
    // the file, else the nearest built-in Montserrat.
    struct RunFont {
        QString value;
        FontMetrics metrics;
    };
    RunFont runFont(const QPsdTextLayerItem::Run &run) const;
    bool copyFontFile(const TtfFace &face) const;
    // Color emoji (see emojiFont): a font of the strike of a color bitmap
    // font, scaled to the run's size; the style_text_font value
    // "emoji <variable>"
    struct EmojiFont {
        QString variable;   // C variable of the lv_font_t pointer
        QString fileName;   // below fonts/
        int strike = 0;     // px
        int size = 0;       // px
        int up = 0;         // px the glyphs are drawn higher
        FontMetrics metrics;
    };
    mutable QList<EmojiFont> emojiFonts;
    mutable QSet<QString> emojiFiles; // copied to fonts/ by this export
    bool emojiDrawn(const QPsdTextLayerItem *text, const QPsdTextLayerItem::Run &run) const;
    FontMetrics emojiExtent(const QPsdTextLayerItem::Run &run) const;
    QString emojiFont(const QPsdTextLayerItem::Run &run, int up, const FontMetrics &metrics) const;
    void saveEmojiFontHelper(QTextStream &out, const QString &baseName) const;
    // A run's font as Photoshop draws it: a wrapper lv_font_t around base (a
    // fontExpression value) that passes the glyphs' coverage through a table
    // (glyphTable), slants them (faux italic) and draws them shift px higher
    // (baseline shift) (saveSource); the style_text_font value
    // "shifted <variable>". One wrapper does all three: its glyphs carry the
    // wrapper as their font, so a wrapper of a wrapper would not find its own.
    struct ShiftedFont {
        QString variable;   // C variable of the wrapper's lv_font_t pointer
        QString base;       // style_text_font value of the font it wraps
        int shift = 0;      // px, positive = up
        bool slant = false; // Photoshop's faux italic
        int table = -1;     // index in glyphTables, -1 for none
        int right = 0;      // px the glyphs are moved to the right (addSlantRoom)
    };
    mutable QList<ShiftedFont> shiftedFonts;
    // baseValue itself when the wrapper would change nothing
    QString shiftedFont(const QString &baseValue, int shift, bool slant, int table, int right = 0) const;
    // fontValue with its glyphs moved right px to the right
    QString movedFont(const QString &fontValue, int right) const;
    // The font of a text's drop shadow copies: without the text gamma, which
    // depends on the text's own colors
    QString shadowFont(const QString &fontValue) const;
    // Coverage tables (256 entries) of the wrapper fonts, one per different
    // table
    struct GlyphTable {
        QByteArray values;
        QString note;       // what it stands for, a comment in the C source
        bool threshold = false; // anti-aliasing None, not the text gamma
    };
    mutable QList<GlyphTable> glyphTables;
    // The table for the glyphs of run, drawn with font in color on backdrop;
    // -1 when none applies (see the definition)
    int glyphTable(const QPsdTextLayerItem *text, const QPsdTextLayerItem::Run &run, const RunFont &font,
                   const QColor &color, const std::optional<QColor> &backdrop) const;
    // The one opaque color beneath the whole text, nullopt when there is none
    std::optional<QColor> flatBackdrop(const QModelIndex &textIndex) const;
    QString imageSourcePath(const QString &imageName) const;
    void emitGradient(QTextStream &out, const GradientDef &grad) const;
    void emitElement(QTextStream &out, const Element &element, const QString &parentVar,
                     int indent, int *counter, const QSet<QString> &exportIds) const;
};

bool QPsdExporterLvglPlugin::exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const
{
    if (!initializeExport(model, to, config)) {
        return false;
    }
    exportedImages.clear();
    exportedGradients.clear();
    gradientCounter = 0;
    ttfFaces.clear();
    exportedFonts.clear();
    emojiFonts.clear();
    emojiFiles.clear();
    usesVector = false;
    usesWarpText = false;
    usesWarpMesh = false;
    usesPlaceMarker = false;
    usesDissolve = false;
    usesSatin = false;
    exportedMasks.clear();
    const QSize targetSize = config.targetSize.isEmpty() ? canvasSize() : config.targetSize;
    usesSpans = false;
    shiftedFonts.clear();
    glyphTables.clear();

    ExportData exports;

    Element view;
    view.type = "view";
    outputRect(QRect(QPoint(0, 0), targetSize), &view);
    view.attributes.insert("style_pad_all", "0");
    view.attributes.insert("scrollbar_mode", "off");

    clippedNatively.clear();
    drawnAdjustments.clear();
    if (!traverseChildren(QModelIndex {}, &view, &exports))
        return false;

    // Flattened PSD: the merged image stands for the screen only when the
    // document has no layers. Layers that produced nothing leave it empty.
    if (model->rowCount(QModelIndex {}) == 0) {
        const QImage merged = model->guiLayerTreeItemModel()->mergedImage();
        if (!merged.isNull()) {
            imageStore = QPsdImageStore(dir, "images"_L1);
            const QRect rect { QPoint { 0, 0 }, canvasSize() };
            if (merged.width() > lvglMaxImageWidth) {
                Element screen;
                screen.type = "lv_obj";
                outputRect(rect, &screen);
                if (!appendImageTiles("merged.png"_L1, merged, &screen))
                    reportUnsupported(u"merged image"_s, u"layer image"_s);
                view.children.append(screen);
            } else {
                const QString name = imageStore.save("merged.png"_L1, merged, "PNG");
                QFileInfo fi(name);
                QString imageName = fi.completeBaseName();
                exportedImages.append(qMakePair(imageName, name));
                Element img;
                img.type = "lv_image";
                outputRect(rect, &img);
                img.attributes.insert("src", imageName);
                view.children.append(img);
            }
        }
    }

    // LVGL's PNG decoder corrupts its heap on 16-bit-per-channel PNGs
    {
        const QDir imageDir(dir.absoluteFilePath("images"_L1));
        const auto pngs = imageDir.entryInfoList({ "*.png"_L1 }, QDir::Files);
        for (const QFileInfo &fi : pngs) {
            QFile f(fi.absoluteFilePath());
            if (!f.open(QIODevice::ReadOnly))
                continue;
            const QByteArray head = f.read(26); // IHDR bit depth is byte 24
            f.close();
            if (head.size() < 25 || static_cast<quint8>(head.at(24)) == 8)
                continue;
            QImage img(fi.absoluteFilePath());
            if (img.isNull())
                continue;
            img = img.convertToFormat(QImage::Format_ARGB32);
            img.save(fi.absoluteFilePath(), "PNG");
        }
    }

    const QString baseName = "main_screen"_L1;
    if (!saveHeader(baseName, exports))
        return false;

    if (!saveSource(baseName, view, exports, targetSize))
        return false;

    return true;
}

bool QPsdExporterLvglPlugin::outputBase(const QModelIndex &index, Element *element, QRect rectBounds) const
{
    const QPsdAbstractLayerItem *item = model()->layerItem(index);
    QRect rect;
    if (rectBounds.isEmpty()) {
        rect = item->rect();
    } else {
        rect = rectBounds;
    }

    // Fill opacity is baked into the layer image when effects are present,
    // so only the opacity that remains to be applied at display time is set.
    if (const auto opac = displayOpacity(item))
        element->attributes.insert("style_opa", QString::number(qRound(*opac * 255)));

    outputRect(rect, element);
    return true;
}

bool QPsdExporterLvglPlugin::outputRect(const QRect &rect, Element *element) const
{
    element->attributes.insert("x", QString::number(rect.x()));
    element->attributes.insert("y", QString::number(rect.y()));
    element->attributes.insert("width", QString::number(rect.width()));
    element->attributes.insert("height", QString::number(rect.height()));
    return true;
}

bool QPsdExporterLvglPlugin::outputFolder(const QModelIndex &folderIndex, Element *element, ExportData *exports) const
{
    const auto *folder = dynamic_cast<const QPsdFolderLayerItem *>(model()->layerItem(folderIndex));
    // Only set type and base attributes if this is a new element (not the root view)
    if (element->type.isEmpty()) {
        element->type = "lv_obj";
        if (!outputBase(folderIndex, element))
            return false;
    }

    // An artboard shows its contents only inside its rectangle, over its
    // background colour: an lv_obj at the artboard rect, which clips its
    // children (no LV_OBJ_FLAG_OVERFLOW_VISIBLE), with the children placed
    // relative to it
    if (folder && folder->artboardRect().isValid()) {
        const QRect rect = folder->artboardRect();
        Element artboard;
        artboard.type = "lv_obj";
        outputRect(rect, &artboard);
        // Strip the widget decoration LVGL's theme adds
        artboard.attributes.insert("style_border_width", "0");
        artboard.attributes.insert("style_pad_all", "0");
        artboard.attributes.insert("style_radius", "0");
        artboard.attributes.insert("scrollbar_mode", "off");
        artboard.attributes.insert("scrollable", "false");
        const QColor color = folder->artboardBackground();
        if (color.isValid() && color.alpha() > 0) {
            artboard.attributes.insert("style_bg_color", u"0x%1"_s.arg(color.rgb() & 0xFFFFFF, 6, 16, QChar('0')));
            artboard.attributes.insert("style_bg_opa", QString::number(color.alpha()));
        } else {
            artboard.attributes.insert("style_bg_opa", "0");
        }
        if (!traverseChildren(folderIndex, &artboard, exports))
            return false;
        // The children were placed in canvas coordinates
        for (Element &e : artboard.children) {
            if (e.attributes.contains("x") && e.attributes.contains("y")) {
                e.attributes.insert("x", QString::number(e.attributes.value("x").toInt() - rect.x()));
                e.attributes.insert("y", QString::number(e.attributes.value("y").toInt() - rect.y()));
            }
        }
        element->children.append(artboard);
        return true;
    }

    return traverseChildren(folderIndex, element, exports);
}

// Clipping groups. Photoshop draws the layers clipped to a base only where
// the base has pixels, and gives the whole group the base's opacity and blend
// mode. LVGL clips children to their parent's box, rounded by style_radius
// when style_clip_corner is set, so a base whose coverage is its box
// (clipsToBox) is native: it and its clipped layers sit in a plain lv_obj at
// the base's box that carries the base's opacity (as style_opa_layered, the
// group as a whole), blend mode, visibility and id. Any other base keeps its
// clipped layers unclipped, each reported as "clipping mask"
// (reportOmissions).
bool QPsdExporterLvglPlugin::traverseChildren(const QModelIndex &parentIndex, Element *parent, ExportData *exports) const
{
    for (int i = model()->rowCount(parentIndex) - 1; i >= 0; i--) {
        const QModelIndex childIndex = model()->index(i, 0, parentIndex);

        const QModelIndexList clipped = clippedLayers(childIndex);
        if (clipped.isEmpty()) {
            if (!traverseTree(childIndex, parent, exports, std::nullopt))
                return false;
            continue;
        }

        Element holder;
        if (!traverseTree(childIndex, &holder, exports, std::nullopt))
            return false;
        if (holder.children.size() != 1 || !clipsToBox(childIndex, holder.children.first())) {
            // The clipped layers follow as ordinary layers, reported
            parent->children.append(holder.children);
            continue;
        }

        const auto *baseItem = model()->layerItem(childIndex);
        Element base = holder.children.takeFirst();
        Element clip;
        clip.type = "lv_obj";
        clip.id = base.id;
        base.id.clear();
        const int cx = base.attributes.value("x").toInt();
        const int cy = base.attributes.value("y").toInt();
        for (const char *key : { "x", "y", "hidden", "blend_mode" }) {
            if (base.attributes.contains(QLatin1StringView(key)))
                clip.attributes.insert(QLatin1StringView(key), base.attributes.take(QLatin1StringView(key)));
        }
        clip.attributes.insert("width", base.attributes.value("width"));
        clip.attributes.insert("height", base.attributes.value("height"));
        base.attributes.insert("x", "0");
        base.attributes.insert("y", "0");
        // Strip the widget decoration LVGL's theme adds
        clip.attributes.insert("style_bg_opa", "0");
        clip.attributes.insert("style_border_width", "0");
        clip.attributes.insert("style_pad_all", "0");
        clip.attributes.insert("scrollbar_mode", "off");
        const QString radius = base.attributes.value("style_radius");
        if (!radius.isEmpty() && radius != "0"_L1) {
            clip.attributes.insert("style_radius", radius);
            clip.attributes.insert("style_clip_corner", "true");
        } else {
            clip.attributes.insert("style_radius", "0");
        }
        // The base's opacity applies to the whole group, its fill opacity to
        // the base alone (clipsToBox: no effects, so style_opa is both)
        base.attributes.remove("style_opa");
        if (baseItem->opacity() < 1.0)
            clip.attributes.insert("style_opa_layered", QString::number(qRound(baseItem->opacity() * 255)));
        if (baseItem->fillOpacity() < 1.0)
            base.attributes.insert("style_opa", QString::number(qRound(baseItem->fillOpacity() * 255)));
        clip.children.append(base);

        for (const QModelIndex &c : clipped) {
            clippedNatively.insert(model()->layerItem(c));
            Element inside;
            if (!traverseTree(c, &inside, exports, std::nullopt))
                return false;
            // relative to the container
            for (Element &e : inside.children) {
                if (e.attributes.contains("x") && e.attributes.contains("y")) {
                    e.attributes.insert("x", QString::number(e.attributes.value("x").toInt() - cx));
                    e.attributes.insert("y", QString::number(e.attributes.value("y").toInt() - cy));
                }
                clip.children.append(e);
            }
        }
        parent->children.append(clip);
        i -= clipped.size();
    }
    return true;
}

QModelIndexList QPsdExporterLvglPlugin::clippedLayers(const QModelIndex &baseIndex) const
{
    const auto *gui = model()->guiLayerTreeItemModel();
    // The rows right above the base
    QModelIndexList clipped;
    for (int row = baseIndex.row() - 1; gui && row >= 0; --row) {
        const QModelIndex c = model()->index(row, 0, baseIndex.parent());
        const auto *item = model()->layerItem(c);
        if (!item || item->record().clipping() != QPsdLayerRecord::NonBase
            || model()->mapFromSource(gui->clippingMaskIndex(model()->mapToSource(c))) != baseIndex)
            break;
        clipped.append(c);
    }
    // A clipped adjustment layer has no object (reportOmissions)
    if (std::all_of(clipped.cbegin(), clipped.cend(), [&](const QModelIndex &c) {
            return model()->layerItem(c)->type() == QPsdAbstractLayerItem::Adjustment;
        })) {
        clipped.clear();
    }
    return clipped;
}

// Whether the clipping base at baseIndex, drawn as base, covers exactly its
// box: a rectangle or rounded rectangle shape (or a fill without a path)
// drawn with an opaque fill and no border, or an image layer whose pixels
// are all opaque; without a mask, effects, blur or transform. Text, paths,
// ellipses, images with transparency and masked bases are alpha-shaped
// (their clipped layers stay reported).
bool QPsdExporterLvglPlugin::clipsToBox(const QModelIndex &baseIndex, const Element &base) const
{
    const auto *item = model()->layerItem(baseIndex);
    if (!item || !item->layerMask().isNull() || !lvglLayerEffects(item).isEmpty() || item->layerBlur() > 0)
        return false;
    if (!base.children.isEmpty() || base.attributes.value("width").toInt() <= 0
        || base.attributes.value("height").toInt() <= 0)
        return false;
    for (auto it = base.attributes.constBegin(); it != base.attributes.constEnd(); ++it) {
        if (it.key().startsWith("style_transform"_L1) || it.key().startsWith("style_shadow"_L1))
            return false;
    }

    switch (item->type()) {
    case QPsdAbstractLayerItem::Shape: {
        const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
        const auto pathType = shape->pathInfo().type;
        if (pathType != QPsdAbstractLayerItem::PathInfo::None
            && pathType != QPsdAbstractLayerItem::PathInfo::Rectangle
            && pathType != QPsdAbstractLayerItem::PathInfo::RoundedRectangle)
            return false;
        if (base.type != "lv_obj"_L1 || base.attributes.value("style_border_width") != "0"_L1
            || base.attributes.value("style_bg_opa") != "255"_L1)
            return false;
        if (const QGradient *gradient = shape->brush().gradient()) {
            for (const auto &stop : gradient->stops()) {
                if (stop.second.alpha() < 255)
                    return false;
            }
        } else if (shape->brush().style() != Qt::SolidPattern || shape->brush().color().alpha() < 255) {
            return false;
        }
        return true; }
    case QPsdAbstractLayerItem::Image: {
        if (base.type != "lv_image"_L1 || item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None)
            return false;
        // The image is drawn at the layer's rect
        if (base.attributes.value("width").toInt() != item->rect().width()
            || base.attributes.value("height").toInt() != item->rect().height())
            return false;
        const QImage image = item->image();
        if (image.isNull() || image.size() != item->rect().size())
            return false;
        if (!image.hasAlphaChannel())
            return true;
        const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < argb.height(); ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
            for (int x = 0; x < argb.width(); ++x) {
                if (qAlpha(line[x]) != 255)
                    return false;
            }
        }
        return true; }
    default:
        return false;
    }
}

// A group's opacity and visibility belong to the group as a whole. LVGL's
// style_opa only scales the opacity each child is drawn with, so overlapping
// children of a partially transparent group blend twice; style_opa_layered
// instead renders the group into a layer of its own and composites that once.
// Every folder therefore goes through this container, whatever kind of group
// it is (plain, id-bearing, Native or Component).
void QPsdExporterLvglPlugin::outputGroup(const QModelIndex &folderIndex,
                                         const QPsdExporterTreeItemModel::ExportHint &hint,
                                         Element *element, ExportData *exports, QRect *groupRect) const
{
    const auto *item = model()->layerItem(folderIndex);
    element->type = "lv_obj";
    if (!outputBase(folderIndex, element))
        return;

    // Children keep their canvas coordinates and LVGL clips them to the
    // container, so a group without a rect of its own has to span the canvas.
    const QRect rect = item->rect().isEmpty() ? QRect(QPoint(0, 0), canvasSize()) : item->rect();
    outputRect(rect, element);
    if (groupRect)
        *groupRect = rect;

    // Strip the widget decoration LVGL's theme adds: this is a plain group
    element->attributes.insert("style_bg_opa", "0");
    element->attributes.insert("style_border_width", "0");
    element->attributes.insert("style_pad_all", "0");
    element->attributes.insert("style_radius", "0");
    element->attributes.insert("scrollbar_mode", "off");

    // outputBase put the group opacity into style_opa, which does not apply
    // to the group as a whole; move it to style_opa_layered
    element->attributes.remove("style_opa");
    if (const auto opac = displayOpacity(item))
        element->attributes.insert("style_opa_layered", QString::number(qRound(*opac * 255)));

    if (!hint.visible || !item->isVisible())
        element->attributes.insert("hidden", "true");

    outputFolder(folderIndex, element, exports);
}

// The native LVGL form of the blend mode of the layer or group at index,
// None when it has none or when the blend changes nothing in Photoshop. Photoshop blends
// a layer with what lies beneath it inside its nearest isolated group (any
// group but a Pass Through one) and shows the layer unchanged where that is
// transparent. A layer with nothing visible beneath it in such a group is
// therefore drawn as Normal, while LVGL's blend modes, which ignore the
// alpha of what is beneath, would blend it with whatever lies outside the
// group instead (Multiply against a transparent group layer even gives
// black).
QPsdExporterLvglPlugin::BlendForm QPsdExporterLvglPlugin::nativeBlendMode(const QModelIndex &index) const
{
    const auto *item = model()->layerItem(index);
    if (!item)
        return {};
    const bool group = item->type() == QPsdAbstractLayerItem::Folder;
    const BlendForm lvBlend = lvglBlendForm(group ? lvglGroupBlendMode(item) : item->record().blendMode(), group);
    if (lvBlend.recipe == BlendForm::None)
        return {};
    QModelIndex current = index;
    while (true) {
        // Rows are ordered top to bottom: the layers beneath follow
        for (int row = current.row() + 1; row < model()->rowCount(current.parent()); ++row) {
            const auto *below = model()->layerItem(model()->index(row, 0, current.parent()));
            if (below && below->isVisible() && below->type() != QPsdAbstractLayerItem::Adjustment)
                return lvBlend;
        }
        const QModelIndex parent = current.parent();
        if (!parent.isValid())
            return lvBlend; // the document: blend as before
        const auto *group = model()->layerItem(parent);
        if (!group || lvglGroupBlendMode(group) != QPsdBlend::PassThrough)
            return {}; // nothing beneath inside an isolated group
        current = parent;
    }
}

// The multi-pass blend forms, drawn over the layer's box B with plain LVGL
// objects (x, y, width and height of element, in parent's coordinates):
//  - W: a white rect at B with LV_BLEND_MODE_DIFFERENCE, 1 - x of what is
//    beneath;
//  - INV: the layer inverted, 1 - s. An image without children as an image
//    recoloured white with the image over it in DIFFERENCE, which keeps the
//    image's alpha; anything else (a group, a shape, a label) as the element
//    with a white rect in DIFFERENCE over its box, which turns transparent
//    pixels white, the identity of MULTIPLY only;
//  - a container with a blend mode is composed as a layer of its own; the
//    layer opacity is its style_opa_layered (style_opa would scale each
//    child's draw instead of the composed result), the inverting rects stay
//    opaque.
// F1 Screen: W, INV in MULTIPLY at opacity o, W: 1 - (1 - b)(1 - o s), the
//    Screen of b and s at o.
// F2 Linear Burn: INV in SUBTRACTIVE at o: b - o (1 - s).
// F3 Hard Light: a MULTIPLY container at o with the element and the element
//    in ADDITIVE (b * min(2s, 1)), W, a MULTIPLY container at o with INV and
//    INV in ADDITIVE, W. Per channel one of the two is the identity.
// F4 Linear Light: F2, then the element in ADDITIVE at o: b + o (2s - 1).
// F5 Divide: INV in ADDITIVE at o.
// The forms of F2, F4 and F5 add or subtract INV, so they need the image
// form of INV. Nothing is drawn into an image: the image layer's own PNG is
// all they show.
// The backdrop forms draw a copy BC of the backdrop (backdropCopy: the
// objects of the layers beneath, again) at the layer's box, which has to be
// opaque (clipsToBox):
// R1 Overlay: a container at B with opacity o holding the element, a
//    MULTIPLY container with BC and BC in an ADDITIVE container
//    (s * min(2b, 1)), W, a MULTIPLY container with INV(BC) and INV(BC) in
//    ADDITIVE (min(2 (1 - b), 1)), W: F3 with b and s swapped, mixed with b
//    at o. Where BC is transparent each MULTIPLY is the identity: s, as in
//    Photoshop.
// R3 Darken: a SUBTRACTIVE container at o holding BC and the element in
//    SUBTRACTIVE: b - o max(b - s, 0) = (1 - o) b + o min(b, s).
// R3 Lighten: an ADDITIVE container at o holding the element and BC in a
//    SUBTRACTIVE container: b + o max(s - b, 0). Neither clamps, so they are
//    exact; they need an opaque backdrop (backdropComposite).
bool QPsdExporterLvglPlugin::appendBlendRecipe(const QModelIndex &index, const Element &element, Element *parent,
                                               const BlendForm *formOverride) const
{
    const auto *item = model()->layerItem(index);
    const BlendForm form = formOverride ? *formOverride : nativeBlendMode(index);
    if (!item || form.recipe == BlendForm::None || form.recipe == BlendForm::Single)
        return false;
    // One object at its box: an id, a touch area or a hidden flag would be
    // repeated over the passes, a shadow or a transform drawn outside the
    // box would be cut off by the containers
    const auto &attrs = element.attributes;
    if (!element.id.isEmpty() || attrs.value("hidden") == "true"_L1)
        return false;
    if (!attrs.contains("x"_L1) || !attrs.contains("y"_L1)
        || attrs.value("width").toInt() <= 0 || attrs.value("height").toInt() <= 0)
        return false;
    for (auto it = attrs.constBegin(); it != attrs.constEnd(); ++it) {
        if (it.key().startsWith("style_shadow"_L1) || it.key().startsWith("style_transform"_L1)
            || it.key().startsWith("image_rotation"_L1) || it.key().startsWith("image_scale"_L1)
            || it.key().startsWith("style_outline"_L1))
            return false;
    }
    // Clipping groups keep their native clip container (traverseChildren)
    if (item->record().clipping() == QPsdLayerRecord::NonBase)
        return false;
    if (index.row() > 0) {
        const auto *above = model()->layerItem(model()->index(index.row() - 1, 0, index.parent()));
        if (above && above->record().clipping() == QPsdLayerRecord::NonBase)
            return false;
    }
    // The layer's own alpha has to be kept where INV is added or subtracted
    const bool imageInverse = element.type == "lv_image"_L1 && element.children.isEmpty();
    const bool backdropForm = form.recipe == BlendForm::Overlay || form.recipe == BlendForm::Darken
        || form.recipe == BlendForm::Lighten;
    if (!imageInverse && !backdropForm && form.recipe != BlendForm::Screen && form.recipe != BlendForm::HardLight)
        return false;

    const QString x = attrs.value("x");
    const QString y = attrs.value("y");
    const QString w = attrs.value("width");
    const QString h = attrs.value("height");
    QList<Element> backdrop; // BC, at (0, 0) of the box
    if (backdropForm) {
        const QRect box(attrs.value("x").toInt(), attrs.value("y").toInt(), w.toInt(), h.toInt());
        if (!clipsToBox(index, element))
            return false;
        const auto copy = backdropCopy(index, *parent, box.topLeft());
        if (!copy)
            return false;
        if (form.recipe != BlendForm::Overlay && backdropComposite(index, box).isNull())
            return false;
        backdrop = *copy;
    }
    const auto opac = displayOpacity(item);
    const int opa = opac ? qRound(*opac * 255) : 255;

    // The element at (0, 0) of a container, drawn Normal and opaque
    Element content = element;
    for (const char *key : { "style_opa", "style_opa_layered", "blend_mode", "hidden" })
        content.attributes.remove(QLatin1StringView(key));
    content.attributes.insert("x", "0");
    content.attributes.insert("y", "0");

    const auto box = [&](const QString &px, const QString &py) {
        Element e;
        e.type = "lv_obj";
        e.attributes.insert("x", px);
        e.attributes.insert("y", py);
        e.attributes.insert("width", w);
        e.attributes.insert("height", h);
        e.attributes.insert("style_border_width", "0");
        e.attributes.insert("style_radius", "0");
        e.attributes.insert("style_pad_all", "0");
        e.attributes.insert("scrollbar_mode", "off");
        return e;
    };
    // A white rect inverting what is beneath it
    const auto invert = [&](const QString &px, const QString &py) {
        Element e = box(px, py);
        e.attributes.insert("style_bg_color", "0xffffff");
        e.attributes.insert("style_bg_opa", "255");
        e.attributes.insert("blend_mode", "LV_BLEND_MODE_DIFFERENCE");
        return e;
    };
    // A transparent container; mode and opacity make it a layer of its own
    const auto container = [&](const QString &px, const QString &py, const QString &mode, int o) {
        Element e = box(px, py);
        e.attributes.insert("style_bg_opa", "0");
        if (!mode.isEmpty())
            e.attributes.insert("blend_mode", mode);
        if (o < 255)
            e.attributes.insert("style_opa_layered", QString::number(o));
        return e;
    };
    // INV in a container at (px, py)
    const auto inverse = [&](const QString &px, const QString &py, const QString &mode, int o) {
        Element e = container(px, py, mode, o);
        if (imageInverse) {
            Element white = content;
            white.attributes.insert("style_image_recolor", "0xffffff");
            white.attributes.insert("style_image_recolor_opa", "255");
            e.children.append(white);
            Element difference = content;
            difference.attributes.insert("blend_mode", "LV_BLEND_MODE_DIFFERENCE");
            e.children.append(difference);
        } else {
            e.children.append(content);
            e.children.append(invert(u"0"_s, u"0"_s));
        }
        return e;
    };
    // The element itself in mode at (px, py) and opacity o
    const auto blended = [&](const QString &px, const QString &py, const QString &mode, int o) {
        if (imageInverse) {
            Element e = content;
            e.attributes.insert("x", px);
            e.attributes.insert("y", py);
            e.attributes.insert("blend_mode", mode);
            if (o < 255)
                e.attributes.insert("style_opa", QString::number(o));
            return e;
        }
        Element e = container(px, py, mode, o);
        e.children.append(content);
        return e;
    };

    const QString multiply = u"LV_BLEND_MODE_MULTIPLY"_s;
    const QString additive = u"LV_BLEND_MODE_ADDITIVE"_s;
    const QString subtractive = u"LV_BLEND_MODE_SUBTRACTIVE"_s;
    switch (form.recipe) {
    case BlendForm::Screen:
        parent->children.append(invert(x, y));
        parent->children.append(inverse(x, y, multiply, opa));
        parent->children.append(invert(x, y));
        break;
    case BlendForm::LinearBurn:
        parent->children.append(inverse(x, y, subtractive, opa));
        break;
    case BlendForm::HardLight: {
        Element darken = container(x, y, multiply, opa);
        darken.children.append(content);
        darken.children.append(blended(u"0"_s, u"0"_s, additive, 255));
        parent->children.append(darken);
        parent->children.append(invert(x, y));
        Element lighten = container(x, y, multiply, opa);
        lighten.children.append(inverse(u"0"_s, u"0"_s, {}, 255));
        lighten.children.append(inverse(u"0"_s, u"0"_s, additive, 255));
        parent->children.append(lighten);
        parent->children.append(invert(x, y));
        break; }
    case BlendForm::LinearLight:
        parent->children.append(inverse(x, y, subtractive, opa));
        parent->children.append(blended(x, y, additive, opa));
        break;
    case BlendForm::Divide:
        parent->children.append(inverse(x, y, additive, opa));
        break;
    case BlendForm::Overlay: {
        // BC in a container at (0, 0) with mode, inverted when invertIt
        const auto copy = [&](const QString &mode, bool invertIt) {
            Element e = container(u"0"_s, u"0"_s, mode, 255);
            e.children.append(backdrop);
            if (invertIt)
                e.children.append(invert(u"0"_s, u"0"_s));
            return e;
        };
        Element overlay = container(x, y, {}, opa);
        overlay.children.append(content);
        Element darken = container(u"0"_s, u"0"_s, multiply, 255);
        darken.children.append(backdrop);
        darken.children.append(copy(additive, false));
        overlay.children.append(darken);
        overlay.children.append(invert(u"0"_s, u"0"_s));
        Element lighten = container(u"0"_s, u"0"_s, multiply, 255);
        lighten.children.append(backdrop);
        lighten.children.append(invert(u"0"_s, u"0"_s));
        lighten.children.append(copy(additive, true));
        overlay.children.append(lighten);
        overlay.children.append(invert(u"0"_s, u"0"_s));
        parent->children.append(overlay);
        break; }
    case BlendForm::Darken: {
        Element darken = container(x, y, subtractive, opa);
        darken.children.append(backdrop);
        Element layer = content;
        layer.attributes.insert("blend_mode", subtractive);
        darken.children.append(layer);
        parent->children.append(darken);
        break; }
    case BlendForm::Lighten: {
        Element lighten = container(x, y, additive, opa);
        lighten.children.append(content);
        Element beneath = container(u"0"_s, u"0"_s, subtractive, 255);
        beneath.children.append(backdrop);
        lighten.children.append(beneath);
        parent->children.append(lighten);
        break; }
    default:
        return false;
    }
    return true;
}

// The backdrop of a layer is what its parent element holds when every group
// above the layer is a Pass Through group drawn into its parent's element
// (outputFolder: no container, no artboard) and no adjustment overlay lies
// beneath: then parent's children are the objects of all the layers beneath,
// in canvas coordinates. A copy of an object with a blend mode would blend
// with the copies instead of the screen, so none may have one.
std::optional<QList<QPsdExporterLvglPlugin::Element>> QPsdExporterLvglPlugin::backdropCopy(
        const QModelIndex &index, const Element &parent, const QPoint &offset) const
{
    for (QModelIndex p = index.parent(); p.isValid(); p = p.parent()) {
        const auto *group = model()->layerItem(p);
        const auto hint = model()->layerHint(p);
        const auto *folder = dynamic_cast<const QPsdFolderLayerItem *>(group);
        if (!group || lvglGroupBlendMode(group) != QPsdBlend::PassThrough || displayOpacity(group)
            || !group->isVisible() || !hint.visible || !hint.id.isEmpty()
            || hint.type != QPsdExporterTreeItemModel::ExportHint::Embed
            || (folder && folder->artboardRect().isValid()))
            return std::nullopt;
    }
    const QModelIndexList covered = adjustmentCovered(index, true);
    if (covered.isEmpty() || parent.children.isEmpty())
        return std::nullopt;
    for (const QModelIndex &c : covered) {
        if (model()->layerItem(c)->type() == QPsdAbstractLayerItem::Adjustment)
            return std::nullopt;
    }
    const std::function<bool(Element *)> strip = [&](Element *e) {
        if (e->attributes.contains("blend_mode"_L1))
            return false;
        e->id.clear();
        for (Element &child : e->children) {
            if (!strip(&child))
                return false;
        }
        return true;
    };
    QList<Element> copies;
    for (const Element &child : parent.children) {
        Element e = child;
        if (!strip(&e))
            return std::nullopt;
        if (e.attributes.contains("x"_L1) && e.attributes.contains("y"_L1)) {
            e.attributes.insert("x", QString::number(e.attributes.value("x").toInt() - offset.x()));
            e.attributes.insert("y", QString::number(e.attributes.value("y").toInt() - offset.y()));
        }
        copies.append(e);
    }
    return copies;
}

QImage QPsdExporterLvglPlugin::backdropComposite(const QModelIndex &index, const QRect &box) const
{
    if (box.isEmpty())
        return {};
    const QModelIndexList covered = adjustmentCovered(index, true);
    if (covered.isEmpty())
        return {};
    QImage composite(box.size(), QImage::Format_ARGB32_Premultiplied);
    composite.fill(Qt::transparent);
    QPainter painter(&composite);
    // covered runs top to bottom
    for (auto it = covered.crbegin(); it != covered.crend(); ++it) {
        const auto *item = model()->layerItem(*it);
        if (item->type() == QPsdAbstractLayerItem::Adjustment || !lvglIsPlainBlend(item->record().blendMode()))
            return {};
        // groups between the layer and the backdrop's group: plain and opaque
        for (QModelIndex p = it->parent(); p.isValid() && p != index.parent(); p = p.parent()) {
            const auto *group = model()->layerItem(p);
            if (!group || !lvglIsPlainBlend(lvglGroupBlendMode(group)) || group->opacity() < 1.0)
                return {};
        }
        painter.setOpacity(displayOpacity(item).value_or(1.0));
        painter.drawImage(item->rect().topLeft() - box.topLeft(), item->image());
    }
    painter.end();
    for (int y = 0; y < composite.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(composite.constScanLine(y));
        for (int x = 0; x < composite.width(); ++x) {
            if (qAlpha(line[x]) != 255)
                return {};
        }
    }
    return composite.convertToFormat(QImage::Format_ARGB32);
}

// Dissolve. Photoshop shows each pixel of the layer either opaque or not at
// all, as many of them as the layer's alpha times its opacity. The generated
// code fills an A8 mask of the layer's box at run time, 255 where a hash of
// the pixel's canvas position is below the opacity and 0 elsewhere, and sets
// it as style_bitmap_mask_src of the layer, which is drawn opaque. Nothing is
// written as an image. The density and the hard dots are Photoshop's, the
// pattern of its noise is not, so the blend mode stays reported
// (reportOmissions).
// Only for a layer that is opaque over its square-cornered box (clipsToBox):
// a mask cannot make the translucent pixels of an image opaque. Any other
// layer, and the base of a clipping group, whose opacity belongs to the whole
// group, stays translucent.
void QPsdExporterLvglPlugin::outputDissolve(const QModelIndex &index, Element *element) const
{
    const auto *item = model()->layerItem(index);
    if (!item || item->type() == QPsdAbstractLayerItem::Folder
        || item->record().blendMode() != QPsdBlend::Dissolve || !clipsToBox(index, *element))
        return;
    auto &attrs = element->attributes;
    const int opa = attrs.value("style_opa").toInt();
    if (opa <= 0 || opa >= 255 || attrs.value("style_radius", u"0"_s) != "0"_L1)
        return; // nothing to dissolve, or antialiased corners
    // The touch area around an interactive layer has the opacity as well
    if (const auto hint = model()->layerHint(index); hint.interactive && !hint.id.isEmpty())
        return;
    if (index.row() > 0) {
        const auto *above = model()->layerItem(model()->index(index.row() - 1, 0, index.parent()));
        if (above && above->record().clipping() == QPsdLayerRecord::NonBase)
            return;
    }
    attrs.remove("style_opa");
    attrs.insert("dissolve_mask", QStringList { attrs.value("x"), attrs.value("y"), attrs.value("width"),
                                                attrs.value("height"), QString::number(opa) }.join(u", "_s));
    usesDissolve = true;
}

// R2. A layer of one opaque colour s over its whole box (clipsToBox: an image
// layer whose pixels are all s, or a shape with the solid fill s) changes
// each colour b beneath it to blend(b, s) mixed with b at the layer
// opacity, qtpsd's blend model (QtPsdGui::customBlend). Like an adjustment
// layer (outputAdjustment), that is fitted per channel on the colours
// beneath the box (backdropComposite, weighted by how often they occur, with
// a light grey ramp) to the stack of plain LVGL blend-mode rectangles
// lvglFitAdjustment gives, drawn at the box in a plain container that stands
// for the layer. The stack is used only when it comes perceptually closer to
// the blend on those colours than the layer drawn as Normal; it is exact on
// them at most, not for the mode in general, so the blend mode stays
// reported. Nothing is drawn into an image.
bool QPsdExporterLvglPlugin::appendBlendFit(const QModelIndex &index, const Element &element, Element *parent) const
{
    const auto *item = model()->layerItem(index);
    if (!item || item->type() == QPsdAbstractLayerItem::Folder)
        return false;
    const QPsdBlend::Mode mode = item->record().blendMode();
    if (lvglIsPlainBlend(mode) || mode == QPsdBlend::Dissolve)
        return false;
    const auto &attrs = element.attributes;
    if (!element.id.isEmpty() || attrs.value("hidden") == "true"_L1 || !clipsToBox(index, element))
        return false;
    for (auto it = attrs.constBegin(); it != attrs.constEnd(); ++it) {
        if (it.key().startsWith("style_outline"_L1) || it.key().startsWith("style_bg_grad"_L1)
            || it.key().startsWith("style_bg_image"_L1) || it.key().startsWith("image_"_L1)
            || it.key() == "blend_mode"_L1)
            return false;
    }
    if (item->record().clipping() == QPsdLayerRecord::NonBase)
        return false;
    if (index.row() > 0) {
        const auto *above = model()->layerItem(model()->index(index.row() - 1, 0, index.parent()));
        if (above && above->record().clipping() == QPsdLayerRecord::NonBase)
            return false;
    }

    // The single colour of the layer
    QRgb colour = 0;
    if (item->type() == QPsdAbstractLayerItem::Image) {
        const QImage image = item->image().convertToFormat(QImage::Format_ARGB32);
        if (image.isNull())
            return false;
        colour = image.pixel(0, 0);
        for (int y = 0; y < image.height(); ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                if (line[x] != colour)
                    return false;
            }
        }
    } else if (item->type() == QPsdAbstractLayerItem::Shape) {
        const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
        if (shape->brush().style() != Qt::SolidPattern)
            return false;
        colour = shape->brush().color().rgba();
    } else {
        return false;
    }
    if (qAlpha(colour) != 255)
        return false;

    const QRect box(attrs.value("x").toInt(), attrs.value("y").toInt(), attrs.value("width").toInt(),
                    attrs.value("height").toInt());
    const QImage backdrop = backdropComposite(index, box);
    if (backdrop.isNull())
        return false;
    QHash<QRgb, qint64> counts;
    for (int y = 0; y < backdrop.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(backdrop.constScanLine(y));
        for (int x = 0; x < backdrop.width(); ++x)
            ++counts[line[x]];
    }
    // In a fixed order, so the fit does not depend on the hash order
    QList<QRgb> keys = counts.keys();
    std::sort(keys.begin(), keys.end());
    const int n = int(keys.size());
    QImage probe(n + 256, 1, QImage::Format_ARGB32_Premultiplied);
    QRgb *probeLine = reinterpret_cast<QRgb *>(probe.scanLine(0));
    for (int i = 0; i < n; ++i)
        probeLine[i] = keys.at(i);
    for (int x = 0; x < 256; ++x)
        probeLine[n + x] = qRgb(x, x, x);
    const QImage input = probe.copy();
    QImage source(probe.size(), QImage::Format_ARGB32_Premultiplied);
    source.fill(colour);
    const qreal opacity = displayOpacity(item).value_or(1.0);
    QtPsdGui::customBlend(probe, source, mode, opacity);
    const QRgb *in = reinterpret_cast<const QRgb *>(input.constScanLine(0));
    const QRgb *out = reinterpret_cast<const QRgb *>(probe.constScanLine(0));

    std::array<LvglChannelSamples, 3> samples;
    QList<LvglColourSample> colours;
    const double pixels = double(backdrop.width()) * backdrop.height();
    double normalCost = 0;
    for (int i = 0; i < n; ++i) {
        const double w = counts.value(keys.at(i)) * 65536.0 / pixels;
        const QRgb target = out[i] | 0xFF000000u;
        samples[0].add(qRed(in[i]), qRed(target), w, true);
        samples[1].add(qGreen(in[i]), qGreen(target), w, true);
        samples[2].add(qBlue(in[i]), qBlue(target), w, true);
        colours.append({ in[i], target, w });
        // The layer drawn as Normal at its opacity
        const auto mix = [&](int b, int c) { return qRound(b + (c - b) * opacity); };
        const QRgb normal = qRgb(mix(qRed(in[i]), qRed(colour)), mix(qGreen(in[i]), qGreen(colour)),
                                 mix(qBlue(in[i]), qBlue(colour)));
        normalCost += w * lvglColourDistance(normal, target);
    }
    for (int x = 0; x < 256; ++x) {
        samples[0].add(x, qRed(out[n + x]), 1, false);
        samples[1].add(x, qGreen(out[n + x]), 1, false);
        samples[2].add(x, qBlue(out[n + x]), 1, false);
    }
    const auto fit = lvglFitAdjustment(samples);
    if (!fit || lvglAdjustmentCost(colours, *fit) >= normalCost)
        return false;

    Element holder;
    holder.type = "lv_obj";
    outputRect(box, &holder);
    holder.attributes.insert("style_bg_opa", "0");
    holder.attributes.insert("style_border_width", "0");
    holder.attributes.insert("style_radius", "0");
    holder.attributes.insert("style_pad_all", "0");
    holder.attributes.insert("scrollbar_mode", "off");
    const QString radius = attrs.value("style_radius");
    for (const LvglStackStep &step : lvglStackSteps(*fit)) {
        Element e;
        e.type = "lv_obj";
        outputRect(QRect(QPoint(0, 0), box.size()), &e);
        const QRgb rgb = qRgb(step.color[0], step.color[1], step.color[2]);
        e.attributes.insert("style_bg_color", u"0x%1"_s.arg(rgb & 0xFFFFFF, 6, 16, QChar('0')));
        e.attributes.insert("style_bg_opa", "255");
        e.attributes.insert("style_border_width", "0");
        e.attributes.insert("style_radius", radius.isEmpty() ? u"0"_s : radius);
        e.attributes.insert("style_pad_all", "0");
        e.attributes.insert("scrollbar_mode", "off");
        e.attributes.insert("blend_mode", step.mode);
        holder.children.append(e);
    }
    parent->children.append(holder);
    return true;
}

void QPsdExporterLvglPlugin::reportBlendOmission(const QPsdAbstractLayerItem *item, QPsdBlend::Mode mode) const
{
    reportUnsupported(item, (item->type() == QPsdAbstractLayerItem::Folder ? u"group blend mode %1"_s
                                                                           : u"blend mode %1"_s)
                                .arg(lvglBlendName(mode)));
}

void QPsdExporterLvglPlugin::reportBlendRecipeOmission(const QPsdAbstractLayerItem *item, const BlendForm &form) const
{
    if (!form.exact)
        return;
    reportBlendOmission(item, item->type() == QPsdAbstractLayerItem::Folder ? lvglGroupBlendMode(item)
                                                                            : item->record().blendMode());
}

bool QPsdExporterLvglPlugin::traverseTree(const QModelIndex &index, Element *parent, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload) const
{
    const QPsdAbstractLayerItem *item = model()->layerItem(index);
    const auto hint = model()->layerHint(index);
    const auto id = toSnakeCase(hint.id);
    auto type = hint.type;
    if (hintOverload.has_value()) {
        type = *hintOverload;
    }

    // Layer is consumed by a Native Button's textSource/imageSource; the
    // button emits its content, so don't emit this layer standalone.
    if (isMergedSource(index))
        return true;

    // A layer that gets no element is reported, unless hidden: it would not
    // have painted anyway
    const auto reportNoElement = [this](const QModelIndex &i, const QString &attribute) {
        const auto *layer = model()->layerItem(i);
        if (model()->layerHint(i).visible && layer->isVisible())
            reportUnsupported(layer, attribute);
    };

    // An adjustment layer: blend-mode overlays where it has a native form
    if (item->type() == QPsdAbstractLayerItem::Adjustment
        && type != QPsdExporterTreeItemModel::ExportHint::Merged
        && type != QPsdExporterTreeItemModel::ExportHint::Skip) {
        adjustmentExact = false;
        if (hint.visible)
            outputAdjustment(index, parent);
        reportOmissions(index);
        return true;
    }

    switch (type) {
    case QPsdExporterTreeItemModel::ExportHint::Embed: {
        Element element;
        element.id = id;
        outputBase(index, &element);
        QRect groupRect;
        drawn = {};
        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            // Reported before the children, which reset drawn
            reportOmissions(index);
            // A group needs a container of its own as soon as its opacity,
            // its visibility, an id or a native blend mode (applied to the
            // composed group) has to reach the generated code
            if (!id.isEmpty() || displayOpacity(item).has_value() || !hint.visible || !item->isVisible()
                || nativeBlendMode(index).recipe != BlendForm::None) {
                outputGroup(index, hint, &element, exports, &groupRect);
            } else {
                outputFolder(index, parent, exports);
                return true;
            }
            break; }
        case QPsdAbstractLayerItem::Text: {
            outputText(index, &element);
            break; }
        case QPsdAbstractLayerItem::Shape: {
            if (outputSoftVectorMask(index, &element))
                drawn.softVectorMask = true;
            else
                outputShape(index, &element);
            break; }
        case QPsdAbstractLayerItem::Image: {
            if (outputSoftVectorMask(index, &element))
                drawn.softVectorMask = true;
            else
                outputImage(index, &element);
            break; }
        default:
            break;
        }

        // The touch area of an interactive layer takes its place, which a
        // clipping parent would move
        if (item->type() != QPsdAbstractLayerItem::Folder && !(hint.interactive && !id.isEmpty()))
            outputNativeMasks(index, &element);
        if (item->type() != QPsdAbstractLayerItem::Folder)
            outputShadowObjects(index, &element);

        // What LVGL cannot draw of the layer is left out and reported; an
        // adjustment layer has no output at all
        if (item->type() != QPsdAbstractLayerItem::Folder)
            reportOmissions(index);

        outputDissolve(index, &element);

        if (element.type.isEmpty()) {
            if (item->type() == QPsdAbstractLayerItem::Text)
                reportNoElement(index, u"text"_s); // no text runs
            return true;
        }

        if (!hint.visible || !item->isVisible())
            element.attributes.insert("hidden", "true");

        const BlendForm lvBlend = nativeBlendMode(index);
        if (lvBlend.recipe == BlendForm::Single)
            element.attributes.insert("blend_mode", lvBlend.mode);
        else if (lvBlend.recipe != BlendForm::None) {
            if (appendBlendRecipe(index, element, parent))
                break;
            // The exact form does not apply: the fitted stack (R2), else
            // Lighten as Screen, its nearest form; either is reported
            bool fallback = appendBlendFit(index, element, parent);
            if (!fallback && lvBlend.recipe == BlendForm::Lighten) {
                const BlendForm screen { BlendForm::Screen, {}, false };
                fallback = appendBlendRecipe(index, element, parent, &screen);
            }
            reportBlendRecipeOmission(item, lvBlend);
            if (fallback)
                break;
        } else if (appendBlendFit(index, element, parent)) {
            break; // reported by reportOmissions
        }

        if (!id.isEmpty()) {
            if (hint.interactive) {
                Element touchArea;
                touchArea.type = "lv_button";
                touchArea.id = element.id;
                if (groupRect.isValid()) {
                    // The button covers exactly what the group container
                    // covers. The group's opacity stays on the container, so
                    // it is not repeated here as a per-child style_opa.
                    outputRect(groupRect, &touchArea);
                } else {
                    outputBase(index, &touchArea);
                }
                // Remove default button styling
                touchArea.attributes.insert("style_bg_opa", "0");
                touchArea.attributes.insert("style_border_width", "0");
                touchArea.attributes.insert("style_shadow_width", "0");
                touchArea.attributes.insert("style_pad_all", "0"); // Important: no padding to avoid child clipping
                if (!hint.visible || !item->isVisible())
                    touchArea.attributes.insert("hidden", "true");
                element.id = QString();
                // Child position should be relative to parent (0,0)
                element.attributes.insert("x", "0");
                element.attributes.insert("y", "0");
                touchArea.children.append(element);
                parent->children.append(touchArea);
                if (hint.properties.contains("visible"))
                    exports->append({id, "bool"});
            } else {
                if (hint.properties.contains("visible"))
                    exports->append({id, "bool"});
                parent->children.append(element);
            }
        } else {
            parent->children.append(element);
        }
        break; }
    case QPsdExporterTreeItemModel::ExportHint::Native:
    case QPsdExporterTreeItemModel::ExportHint::Component: {
        Element element;
        element.id = id;
        outputBase(index, &element);
        drawn = {};

        // A Native Button whose imageSource a person marked: that layer is
        // exported as an image (export hint) and shown by the button
        if (type == QPsdExporterTreeItemModel::ExportHint::Native
            && (hint.baseElement == QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button
                || hint.baseElement == QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted)
            && indexMergeMap.contains(index)) {
            const auto mergedLayers = indexMergeMap.values(index);
            for (const auto &mergedIndex : mergedLayers) {
                const auto *source = model()->layerItem(mergedIndex);
                if (!source)
                    continue;
                // The button takes only an image from its sources: a text
                // source, or a group, is consumed without an element
                if (source->type() != QPsdAbstractLayerItem::Image
                    && source->type() != QPsdAbstractLayerItem::Shape) {
                    reportNoElement(mergedIndex, source->type() == QPsdAbstractLayerItem::Text
                                                 ? u"button text source"_s : u"button image source"_s);
                    continue;
                }
                imageStore = QPsdImageStore(dir, "images"_L1);
                const QString name = saveLayerImage(source);
                if (name.isEmpty()) {
                    reportNoElement(mergedIndex, u"layer image"_s);
                    continue;
                }
                // The button shows one image: a wider one is kept and reported
                if (QImageReader(dir.filePath("images/"_L1 + name)).size().width() > lvglMaxImageWidth)
                    reportUnsupported(source, u"image width over %1 px"_s.arg(lvglMaxImageWidth));
                const QString imageName = QFileInfo(name).completeBaseName();
                exportedImages.append(qMakePair(imageName, name));
                Element img;
                img.type = "lv_image";
                outputRect(QRect { QPoint { 0, 0 }, source->rect().size() }, &img);
                img.attributes.insert("src", imageName);
                element.children.append(img);
            }
            if (!element.children.isEmpty()) {
                element.type = "lv_button";
                element.attributes.insert("style_bg_opa", "0");
                element.attributes.insert("style_border_width", "0");
                element.attributes.insert("style_shadow_width", "0");
                element.attributes.insert("style_pad_all", "0");
                if (!hint.visible || !item->isVisible())
                    element.attributes.insert("hidden", "true");
                if (!id.isEmpty() && hint.properties.contains("visible"))
                    exports->append({id, "bool"});
                parent->children.append(element);
                reportButtonLayerOmissions(index);
                break;
            }
        }

        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            reportOmissions(index);
            // Native and Component folders are groups like any other: their
            // opacity and visibility apply to the group as a whole
            outputGroup(index, hint, &element, exports);
            break; }
        case QPsdAbstractLayerItem::Text: {
            outputText(index, &element);
            break; }
        case QPsdAbstractLayerItem::Shape: {
            if (outputSoftVectorMask(index, &element))
                drawn.softVectorMask = true;
            else
                outputShape(index, &element);
            break; }
        case QPsdAbstractLayerItem::Image: {
            if (outputSoftVectorMask(index, &element))
                drawn.softVectorMask = true;
            else
                outputImage(index, &element);
            break; }
        default:
            break;
        }

        if (item->type() != QPsdAbstractLayerItem::Folder)
            outputNativeMasks(index, &element);
        if (item->type() != QPsdAbstractLayerItem::Folder)
            outputShadowObjects(index, &element);

        if (item->type() != QPsdAbstractLayerItem::Folder)
            reportOmissions(index);

        outputDissolve(index, &element);

        if (element.type.isEmpty()) {
            if (item->type() == QPsdAbstractLayerItem::Text)
                reportNoElement(index, u"text"_s); // no text runs
            return true;
        }

        if (!hint.visible || !item->isVisible())
            element.attributes.insert("hidden", "true");
        if (const BlendForm lvBlend = nativeBlendMode(index); lvBlend.recipe == BlendForm::Single)
            element.attributes.insert("blend_mode", lvBlend.mode);
        else if (lvBlend.recipe != BlendForm::None)
            reportBlendRecipeOmission(item, lvBlend); // the passes would repeat the component
        if (!id.isEmpty() && hint.properties.contains("visible"))
            exports->append({id, "bool"});
        parent->children.append(element);
        break; }
    case QPsdExporterTreeItemModel::ExportHint::Merged:
        // No element names this layer as its source (isMergedSource() above)
        reportNoElement(index, u"merged export hint"_s);
        return true;
    case QPsdExporterTreeItemModel::ExportHint::Skip:
        return true;
    }
    return true;
}

namespace {

void lvglAppendVectorPath(QStringList *lines, const QString &pts, const QPainterPath &path);

// A layer mask in the form LVGL can clip to
struct LvglMaskBox {
    enum Kind {
        RevealsAll, // hides nothing: no mask to draw
        Box,        // shows box (canvas coordinates, empty: nothing) and hides the rest
        Other,      // soft, partial density or any other shape: no native form
    } kind = Other;
    QRect box;
    int radius = 0; // of the box's corners; half its side is a circle
};

// The corner radius with which box (in mask's coordinates, the bounds of its
// shown pixels) reproduces the antialiased mask, or -1 when none does. The
// corners of radius r leave (4 - pi) * r * r of the box hidden, which gives
// the radius; every pixel has to agree with that rounded box, up to the
// difference between two antialiasings of the same edge.
int lvglMaskCornerRadius(const QImage &mask, const QRect &box)
{
    constexpr int edgeTolerance = 48; // of 255; psb/layer_mask's circle: 32
    double hidden = 0;
    for (int y = box.top(); y <= box.bottom(); ++y) {
        const uchar *line = mask.constScanLine(y);
        for (int x = box.left(); x <= box.right(); ++x)
            hidden += (255 - line[x]) / 255.0;
    }
    const int radius = qRound(std::sqrt(hidden / (4 - M_PI)));
    if (radius <= 0 || 2 * radius > qMin(box.width(), box.height()))
        return -1;
    QImage rounded(box.size(), QImage::Format_Grayscale8);
    if (rounded.isNull())
        return -1;
    rounded.fill(0);
    QPainter painter(&rounded);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::white);
    painter.drawRoundedRect(rounded.rect(), radius, radius);
    painter.end();
    for (int y = 0; y < box.height(); ++y) {
        const uchar *line = mask.constScanLine(box.top() + y) + box.left();
        const uchar *want = rounded.constScanLine(y);
        for (int x = 0; x < box.width(); ++x) {
            if (qAbs(line[x] - want[x]) > edgeTolerance)
                return -1;
        }
    }
    return radius;
}

// The layer mask of item as LVGL's clip box: a mask of fully shown and
// fully hidden pixels whose shown pixels are one rectangle (or none) on a
// hidden default, that rectangle with rounded corners or a circle, whose edge
// is antialiased (lvglMaskCornerRadius), or a mask that shows every pixel. A
// mask with any other value, a hole in a shown default, or a density below
// full (the hidden part stays partly visible) has no native form.
LvglMaskBox lvglLayerMaskBox(const QPsdAbstractLayerItem *item)
{
    LvglMaskBox result;
    const QImage mask = item->layerMask().convertToFormat(QImage::Format_Grayscale8);
    if (mask.isNull())
        return result;
    const QRect maskRect = item->layerMaskRect();
    const quint8 defaultColor = item->layerMaskDefaultColor();
    if (defaultColor != 0 && defaultColor != 255)
        return result;
    QRect shown;
    qint64 shownCount = 0;
    for (int y = 0; y < mask.height(); ++y) {
        const uchar *line = mask.constScanLine(y);
        for (int x = 0; x < mask.width(); ++x) {
            if (line[x] != 0)
                shown |= QRect(x, y, 1, 1);
            if (line[x] == 255)
                ++shownCount;
        }
    }
    if (defaultColor == 255) {
        // Shown around the mask: only a mask without hidden pixels
        if (shownCount == qint64(mask.width()) * mask.height())
            result.kind = LvglMaskBox::RevealsAll;
        return result;
    }
    if (item->layerMaskDensity() < 255)
        return result;
    if (shownCount != qint64(shown.width()) * shown.height()) {
        // The shown pixels are not one rectangle
        const int radius = lvglMaskCornerRadius(mask, shown);
        if (radius < 0)
            return result;
        result.radius = radius;
    }
    result.kind = LvglMaskBox::Box;
    result.box = shown.isEmpty() ? QRect(maskRect.topLeft(), QSize(0, 0)) : shown.translated(maskRect.topLeft());
    return result;
}

} // namespace

// Reports what LVGL cannot draw of the layer at index and the exporter has
// therefore left out: blend modes other than the four native ones,
// adjustment layers (which emit nothing), clipping, masks LVGL cannot show
// and every layer effect the output functions did not draw (see Drawn).
// Text attributes are reported by outputText.
void QPsdExporterLvglPlugin::reportOmissions(const QModelIndex &index) const
{
    const auto *item = model()->layerItem(index);
    if (!item)
        return;
    const auto type = item->type();
    if (type == QPsdAbstractLayerItem::Adjustment) {
        const auto *adjustment = static_cast<const QPsdAdjustmentLayerItem *>(item);
        // Drawn exactly by outputAdjustment's blend-mode overlays
        if (adjustmentExact)
            return;
        reportUnsupported(item,u"adjustment layer %1"_s.arg(lvglAdjustmentName(adjustment->adjustmentKey())));
        return;
    }

    // A blend mode without a native form, or one drawn as the nearest native
    // form; the exact multi-pass forms are reported where they cannot be
    // drawn (reportBlendRecipeOmission)
    const auto blendMode = type == QPsdAbstractLayerItem::Folder ? lvglGroupBlendMode(item) : item->record().blendMode();
    if (!lvglIsPlainBlend(blendMode) && !lvglBlendForm(blendMode, type == QPsdAbstractLayerItem::Folder).exact)
        reportBlendOmission(item, blendMode);

    // A clipped layer needs a base layer below it in the same group; over a
    // box-shaped base it is clipped natively (traverseChildren)
    if (item->record().clipping() == QPsdLayerRecord::NonBase
        && index.row() + 1 < model()->rowCount(index.parent())
        && !clippedNatively.contains(item)) {
        reportUnsupported(item, u"clipping mask"_s);
    }

    // Layer masks are applied to the images of image layers; a shape or a
    // label is clipped to a box-shaped one (outputNativeMasks); a mask
    // that hides nothing changes nothing
    if (!item->layerMask().isNull() && !drawn.layerMask
        && (type == QPsdAbstractLayerItem::Text || type == QPsdAbstractLayerItem::Folder
            || type == QPsdAbstractLayerItem::Shape)
        && lvglLayerMaskBox(item).kind != LvglMaskBox::RevealsAll) {
        reportUnsupported(item, u"layer mask"_s);
    }
    // A shape's vector mask is its geometry; another layer is clipped to a
    // hard one (outputNativeMasks)
    if (type != QPsdAbstractLayerItem::Shape && !drawn.softVectorMask && !drawn.vectorMask
        && item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None) {
        reportUnsupported(item, u"vector mask"_s);
    }

    const auto effects = lvglLayerEffects(item);
    for (const LvglEffect effect : effects) {
        bool isDrawn = false;
        switch (effect) {
        case LvglEffect::InnerShadow:
            // Further inner shadows are reported by outputInnerEffects
            isDrawn = drawn.innerShadow;
            break;
        case LvglEffect::InnerGlow:
            // outputImage leaves the inner glow and the satin to this
            // function (OmitInnerEffectsDrawnNatively)
            isDrawn = drawn.innerGlow;
            break;
        case LvglEffect::Satin:
            isDrawn = drawn.satin;
            break;
        case LvglEffect::BevelEmboss:
            isDrawn = drawn.bevel;
            break;
        case LvglEffect::GradientOverlay:
            // Drawn as a shape's bg_grad (outputShape, which reports the
            // overlays it leaves out itself), or reported by saveLayerImage
            isDrawn = drawn.layerImage || drawn.gradientOverlay;
            break;
        case LvglEffect::ColorOverlay:
            isDrawn = drawn.colorOverlay && !lvglHasSeveralColorOverlays(item);
            break;
        case LvglEffect::Stroke:
            isDrawn = drawn.stroke && item->borders().size() <= 1;
            break;
        case LvglEffect::DropShadow:
            // Further drop shadows are reported by outputBoxShadow
            isDrawn = drawn.dropShadow;
            break;
        case LvglEffect::OuterGlow:
            isDrawn = drawn.outerGlow;
            break;
        case LvglEffect::PatternOverlay:
            isDrawn = drawn.patternOverlay;
            break;
        default:
            break;
        }
        if (!isDrawn)
            reportUnsupported(item, lvglEffectName(effect));
    }
    if (item->layerBlur() > 0)
        reportUnsupported(item, u"layer blur"_s);

    // With effects the fill opacity is applied to the layer image (image
    // layers) or to the glyphs (text); a shape's fill and a group have no
    // place for it
    if ((type == QPsdAbstractLayerItem::Shape || type == QPsdAbstractLayerItem::Folder)
        && item->fillOpacity() < 1.0 && computeEffectiveOpacity(item).hasEffects) {
        reportUnsupported(item, u"fill opacity"_s);
    }
}

// The lv_button of a Native Button with an image source takes the layer's
// bounds, opacity and visibility; the layer's own content, blend mode and
// everything reportOmissions() covers are not drawn
void QPsdExporterLvglPlugin::reportButtonLayerOmissions(const QModelIndex &index) const
{
    const auto *item = model()->layerItem(index);
    switch (item->type()) {
    case QPsdAbstractLayerItem::Shape: {
        const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
        if (shape->brush().style() != Qt::NoBrush || !shape->vscgPatternId().isEmpty())
            reportUnsupported(item, u"fill"_s);
        if (shape->pen().style() != Qt::NoPen)
            reportUnsupported(item, u"stroke"_s);
        break; }
    case QPsdAbstractLayerItem::Image: {
        const auto *image = static_cast<const QPsdImageLayerItem *>(item);
        // Fully transparent pixels show nothing
        const QImage pixels = image->image().convertToFormat(QImage::Format_ARGB32);
        bool painted = false;
        for (int y = 0; y < pixels.height() && !painted; ++y) {
            const auto *line = reinterpret_cast<const QRgb *>(pixels.constScanLine(y));
            painted = std::any_of(line, line + pixels.width(), [](QRgb p) { return qAlpha(p) > 0; });
        }
        if (painted)
            reportUnsupported(item, u"layer image"_s);
        break; }
    case QPsdAbstractLayerItem::Text:
        if (!static_cast<const QPsdTextLayerItem *>(item)->runs().isEmpty())
            reportUnsupported(item, u"text"_s);
        break;
    default:
        break;
    }

    // Blend modes with an exact LVGL form, the native ones included; the
    // others are reported by reportOmissions()
    if (const BlendForm form = nativeBlendMode(index); form.recipe != BlendForm::None)
        reportBlendRecipeOmission(item, form);
    // reportOmissions() reports a shape's and a group's fill opacity
    if ((item->type() == QPsdAbstractLayerItem::Image || item->type() == QPsdAbstractLayerItem::Text)
        && item->fillOpacity() < 1.0 && computeEffectiveOpacity(item).hasEffects) {
        reportUnsupported(item, u"fill opacity"_s);
    }
    // Nothing was drawn (drawn is empty): every mask and effect is reported,
    // the layer mask of an image layer too, which its PNG would have held
    if (item->type() == QPsdAbstractLayerItem::Image && !item->layerMask().isNull()
        && lvglLayerMaskBox(item).kind != LvglMaskBox::RevealsAll) {
        reportUnsupported(item, u"layer mask"_s);
    }
    reportOmissions(index);
}

// The visible non-adjustment layers at and inside index
void QPsdExporterLvglPlugin::visibleLayers(const QModelIndex &index, QModelIndexList *layers, bool withAdjustments) const
{
    const auto *item = model()->layerItem(index);
    if (!item || !item->isVisible() || !model()->layerHint(index).visible)
        return;
    switch (item->type()) {
    case QPsdAbstractLayerItem::Adjustment:
        if (withAdjustments && drawnAdjustments.contains(item))
            layers->append(index);
        break;
    case QPsdAbstractLayerItem::Folder:
        for (int row = 0; row < model()->rowCount(index); ++row)
            visibleLayers(model()->index(row, 0, index), layers, withAdjustments);
        break;
    default:
        layers->append(index);
        break;
    }
}

// Photoshop applies an adjustment to what lies beneath it inside its nearest
// isolated group (any group but a Pass Through one) and leaves transparent
// areas transparent, while LVGL's blend modes ignore the alpha of what is
// beneath and would also change what lies behind the screen. The overlays
// are therefore limited to the bounds of the visible layers beneath.
QModelIndexList QPsdExporterLvglPlugin::adjustmentCovered(const QModelIndex &index, bool withAdjustments) const
{
    QModelIndexList r;
    QModelIndex current = index;
    while (true) {
        const QModelIndex parent = current.parent();
        // Rows are ordered top to bottom: the layers beneath follow
        for (int row = current.row() + 1; row < model()->rowCount(parent); ++row)
            visibleLayers(model()->index(row, 0, parent), &r, withAdjustments);
        if (!parent.isValid())
            break;
        const auto *group = model()->layerItem(parent);
        if (!group || lvglGroupBlendMode(group) != QPsdBlend::PassThrough)
            break;
        current = parent;
    }
    return r;
}

// Clarity/Dehaze changes a colour by where it lies, which no flat rectangle
// gives. Where the covered layers are plain boxes (rounded ones and circles
// too) and what it does to each depends on the distance from the centre of its
// box only, a MULTIPLY rectangle with a radial bg_grad right above each of
// them draws it. Right above, so that the overlay of one layer does not reach
// the layers above it. A stop is the model's output / input there (before,
// after: the covered layers' composite without and with the adjustment). The
// layers keep their own colours.
// nullopt, for the flat stack (outputAdjustment), when:
// - the adjustment has a mask or a clipping base;
// - parent holds anything but one plain object per covered layer;
// - a colour gets brighter, which MULTIPLY cannot do;
// - the drawn colours miss the model's: off by more than 4 levels on average
//   or by more than 12 on over 5% of a layer's pixels.
std::optional<QPsdExporterLvglPlugin::RadialOverlays> QPsdExporterLvglPlugin::radialAdjustment(
        const QModelIndex &index, const QModelIndexList &covered, const QImage &before, const QImage &after,
        int step, const Element &parent) const
{
    const auto *layer = model()->layerItem(index);
    if (layer->record().clipping() == QPsdLayerRecord::NonBase
        || !QtPsdGui::adjustmentWeightMask(static_cast<const QPsdAdjustmentLayerItem *>(layer), nullptr, before.size()).isNull()
        || !backdropCopy(index, parent, QPoint()))
        return std::nullopt;

    RadialOverlays result;
    for (qsizetype i = 0; i < parent.children.size(); ++i) {
        if (parent.children.at(i).attributes.value("hidden") != "true"_L1)
            result.overlays.append({ i, 1, {} });
    }
    if (result.overlays.size() != covered.size())
        return std::nullopt;

    // The layer each pixel shows: 1 is the bottom one, 0 none or a mixture
    QList<quint16> owner(qsizetype(before.width()) * before.height(), 0);
    QList<QRect> boxes;
    for (qsizetype n = 0; n < covered.size(); ++n) {
        const QModelIndex &c = covered.at(covered.size() - 1 - n); // covered runs top to bottom
        const auto *item = model()->layerItem(c);
        const Element &e = parent.children.at(result.overlays.at(n).child);
        const QRect box(e.attributes.value("x").toInt(), e.attributes.value("y").toInt(),
                        e.attributes.value("width").toInt(), e.attributes.value("height").toInt());
        if (n >= 0xFFFF || !e.id.isEmpty() || box != item->rect() || displayOpacity(item)
            || !lvglIsPlainBlend(item->record().blendMode()) || !clipsToBox(c, e))
            return std::nullopt;
        boxes.append(box);
        const QImage image = item->image().convertToFormat(QImage::Format_ARGB32);
        const QRect shown = QRect(box.topLeft(), image.size()) & before.rect();
        for (int y = shown.top(); y <= shown.bottom(); ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y - box.y()));
            quint16 *owners = owner.data() + qsizetype(y) * before.width();
            for (int x = shown.left(); x <= shown.right(); ++x) {
                const int alpha = qAlpha(line[x - box.x()]);
                if (alpha > 0)
                    owners[x] = alpha == 255 ? quint16(n + 1) : 0;
            }
        }
    }

    qint64 total = 0;
    for (qsizetype n = 0; n < boxes.size(); ++n) {
        RadialOverlay &overlay = result.overlays[n];
        const QRect &box = boxes.at(n);
        const QPoint centre = box.topLeft() + QPoint(box.width() / 2, box.height() / 2);
        const QRect scan = box & before.rect();
        const auto eachPixel = [&](auto f) { // f(distance from the centre, input, output)
            for (int y = scan.top(); y <= scan.bottom(); y += step) {
                const QRgb *in = reinterpret_cast<const QRgb *>(before.constScanLine(y));
                const QRgb *out = reinterpret_cast<const QRgb *>(after.constScanLine(y));
                const quint16 *owners = owner.constData() + qsizetype(y) * before.width();
                for (int x = scan.left(); x <= scan.right(); x += step) {
                    if (owners[x] == n + 1)
                        f(std::hypot(x - centre.x(), y - centre.y()), in[x], out[x]);
                }
            }
        };
        const auto channels = [](QRgb c) { return std::array<int, 3> { qRed(c), qGreen(c), qBlue(c) }; };

        double reach = 0;
        qint64 pixels = 0;
        bool brighter = false;
        eachPixel([&](double r, QRgb in, QRgb out) {
            reach = qMax(reach, r);
            ++pixels;
            const auto x = channels(in);
            const auto y = channels(out);
            for (int c = 0; c < 3; ++c)
                brighter |= y[c] > x[c] + 1; // 1: rounding
        });
        if (brighter || reach > 32767) // LVGL's radius is an int16_t
            return std::nullopt;
        if (pixels == 0)
            continue; // nothing of it shows
        overlay.radius = qMax(1, int(std::ceil(reach)));

        // LVGL reads the gradient at r * 256 / radius, 0 to 255. Each channel
        // of a stop is the least-squares m of output = (input * m) >> 8 over
        // the pixels around it; an input of 0 stays 0 whatever m is
        struct Bin {
            std::array<double, 3> product {};
            std::array<double, 3> square {};
            double position = 0;
            qint64 count = 0;
        };
        constexpr int binCount = 64;
        std::array<Bin, binCount> bins;
        const auto position = [&](double r) { return qMin(255.0, r * 256 / overlay.radius); };
        eachPixel([&](double r, QRgb in, QRgb out) {
            const double p = position(r);
            Bin &bin = bins[int(p) * binCount / 256];
            const auto x = channels(in);
            const auto y = channels(out);
            for (int c = 0; c < 3; ++c) {
                bin.product[c] += x[c] * (y[c] + 0.5);
                bin.square[c] += x[c] * x[c];
            }
            bin.position += p;
            ++bin.count;
        });
        QList<LvglGradientStop> ramp;
        for (const Bin &bin : bins) {
            if (bin.count == 0)
                continue;
            std::array<int, 3> m;
            for (int c = 0; c < 3; ++c)
                m[c] = bin.square[c] > 0 ? qBound(0, qRound(bin.product[c] * 256 / bin.square[c]), 255) : 255;
            ramp.append({ qRound(bin.position / bin.count), qRgb(m[0], m[1], m[2]) & 0xFFFFFF, 255 });
        }
        if (ramp.size() == 1)
            ramp.append({ 255, ramp.first().rgb, 255 }); // lv_grad_init_stops needs two
        overlay.stops = lvglCapGradientStops(ramp);

        // The colours this draws against the model's
        std::array<std::array<int, 3>, 256> drawn;
        for (int p = 0; p < 256; ++p) {
            const auto m = lvglGradientRampAt(overlay.stops, p);
            drawn[p] = { int(m[0]), int(m[1]), int(m[2]) };
        }
        double error = 0;
        qint64 off = 0;
        eachPixel([&](double r, QRgb in, QRgb out) {
            const auto &m = drawn[int(position(r))];
            const auto x = channels(in);
            const auto y = channels(out);
            std::array<int, 3> v;
            int worst = 0;
            for (int c = 0; c < 3; ++c) {
                v[c] = (x[c] * m[c]) >> 8;
                worst = qMax(worst, qAbs(v[c] - y[c]));
            }
            error += worst;
            off += worst > 12;
            result.cost += lvglColourDistance(qRgb(v[0], v[1], v[2]), out);
        });
        if (error > 4.0 * pixels || off * 20 > pixels)
            return std::nullopt;
        total += pixels;
    }
    if (total == 0)
        return std::nullopt;
    result.cost *= 65536.0 / total;
    return result;
}

void QPsdExporterLvglPlugin::outputRadialAdjustment(const QPsdAbstractLayerItem *layer, const RadialOverlays &radial,
                                                    Element *parent) const
{
    // Top to bottom: an insertion moves only the children above it
    for (auto it = radial.overlays.crbegin(); it != radial.overlays.crend(); ++it) {
        if (it->stops.isEmpty())
            continue;
        const auto &base = parent->children.at(it->child).attributes;
        const int width = base.value("width").toInt();
        const int height = base.value("height").toInt();
        GradientDef grad;
        grad.name = generateGradientName(layer->name());
        grad.type = GradientDef::Radial;
        grad.p1x = width / 2;
        grad.p1y = height / 2;
        grad.p2x = grad.p1x + it->radius;
        grad.p2y = grad.p1y;
        grad.stops = it->stops;
        exportedGradients.append(grad);

        Element e;
        e.type = "lv_obj";
        for (const char *key : { "x", "y", "width", "height" })
            e.attributes.insert(QLatin1StringView(key), base.value(QLatin1StringView(key)));
        e.attributes.insert("style_bg_opa", "255");
        e.attributes.insert("style_bg_grad", grad.name);
        e.attributes.insert("style_border_width", "0");
        e.attributes.insert("style_radius", base.value("style_radius", u"0"_s));
        e.attributes.insert("style_pad_all", "0");
        e.attributes.insert("scrollbar_mode", "off");
        e.attributes.insert("blend_mode", "LV_BLEND_MODE_MULTIPLY");
        parent->children.insert(it->child + 1, e);
    }
}

// LVGL has no adjustment layers, but its blend modes give
// y = clamp(||((x * m) >> 8) - d1| - d2| + b) per channel as plain colour
// rectangles drawn over the layers beneath: MULTIPLY with m, DIFFERENCE with
// d1 and with d2, then ADDITIVE with b or SUBTRACTIVE with -b, each left out
// where it changes nothing (lvglFitAdjustment). The stack is fitted on the
// colours it is drawn on: the covered layers' colours are passed through
// qtpsd's adjustment model (QtPsdGui::applyAdjustmentToImage) and each
// channel's input -> output pairs, weighted by how often the colour occurs,
// are fitted jointly, so kinds that mix channels (Hue/Saturation, Black &
// White, Gradient Map, Threshold, ...) are fitted too. Clarity/Dehaze looks
// at neighbours: it is fitted on the composite of the covered layers, and
// drawn as radial overlays where they come closer (radialAdjustment). The
// layer opacity is part of the fitted function, so the objects are opaque. A
// layer mask, or the coverage of a clipping base that is not clipped
// natively, becomes the objects' L8 bitmap mask (an allowed adjustment
// weight image), a rectangle of full weight just their size. The covered
// layers stay native objects; nothing is drawn into an image. A fit off by
// more than 1 on a covered colour, a stack under a partial mask weight and
// Clarity/Dehaze (whose result depends on the neighbourhood) stay reported as
// "adjustment layer <Kind>"; the other kinds are only reported.
void QPsdExporterLvglPlugin::outputAdjustment(const QModelIndex &index, Element *parent) const
{
    const auto *layer = static_cast<const QPsdAdjustmentLayerItem *>(model()->layerItem(index));
    const QByteArray key = layer->adjustmentKey();
    if (!layer->isVisible() || !lvglAdjustmentIsFitted(key)
        || !lvglIsPlainBlend(layer->record().blendMode()))
        return;
    // The fit weighs every grey input a little and the colours of the
    // covered layers' own pixels most, those hidden under an opaque pixel of
    // a covered layer above left out (covered runs top to bottom). The
    // adjustment layers drawn beneath change those colours first, as their
    // overlays do.
    const QModelIndexList covered = adjustmentCovered(index, true);
    const auto isAdjustment = [](const QPsdAbstractLayerItem *item) {
        return item->type() == QPsdAbstractLayerItem::Adjustment;
    };
    QRect area;
    for (const QModelIndex &c : covered) {
        const auto *item = model()->layerItem(c);
        if (!isAdjustment(item))
            area |= item->rect();
    }
    const QSize canvas = canvasSize();
    area &= QRect(QPoint(0, 0), canvas);
    const int step = qMax(1, int(std::sqrt(double(canvas.width()) * canvas.height() / 262144.0)));
    std::array<LvglChannelSamples, 3> samples;
    QList<LvglColourSample> colours; // the covered colours with their targets
    std::optional<RadialOverlays> radial;
    if (key == "clrd") {
        // The covered layers composited as they lie, then filtered; each
        // opaque pixel of the covered area is a sample
        if (area.isEmpty() || qint64(canvas.width()) * canvas.height() > 16777216)
            return;
        QImage composite(canvas, QImage::Format_ARGB32_Premultiplied);
        composite.fill(Qt::transparent);
        {
            QPainter painter(&composite);
            for (auto it = covered.crbegin(); it != covered.crend(); ++it) {
                const auto *item = model()->layerItem(*it);
                if (isAdjustment(item)) {
                    const auto *beneath = static_cast<const QPsdAdjustmentLayerItem *>(item);
                    painter.end();
                    QImage straight = composite.convertToFormat(QImage::Format_ARGB32);
                    QtPsdGui::applyAdjustmentToImage(straight, beneath,
                                                     QtPsdGui::adjustmentWeightMask(beneath, nullptr, canvas));
                    composite = straight.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                    painter.begin(&composite);
                    continue;
                }
                painter.setOpacity(item->opacity());
                painter.drawImage(item->rect().topLeft(), item->image());
            }
        }
        const QImage before = composite.convertToFormat(QImage::Format_ARGB32);
        QImage after = before;
        if (!QtPsdGui::applyAdjustmentToImage(after, layer))
            return;
        after = after.convertToFormat(QImage::Format_ARGB32);
        QHash<quint64, qint64> pairs; // input << 32 | output
        qint64 pixels = 0;
        for (int y = area.top(); y <= area.bottom(); y += step) {
            const QRgb *in = reinterpret_cast<const QRgb *>(before.constScanLine(y));
            const QRgb *out = reinterpret_cast<const QRgb *>(after.constScanLine(y));
            for (int x = area.left(); x <= area.right(); x += step) {
                if (qAlpha(in[x]) < 255)
                    continue;
                ++pairs[quint64(in[x]) << 32 | (out[x] | 0xFF000000u)];
                ++pixels;
            }
        }
        if (pixels == 0)
            return;
        // In a fixed order, so the sums and thus the fit do not depend on
        // the hash order
        QList<quint64> keys = pairs.keys();
        std::sort(keys.begin(), keys.end());
        for (const quint64 k : std::as_const(keys)) {
            const QRgb in = QRgb(k >> 32);
            const QRgb out = QRgb(k);
            const double w = pairs.value(k) * 65536.0 / pixels;
            samples[0].add(qRed(in), qRed(out), w, true);
            samples[1].add(qGreen(in), qGreen(out), w, true);
            samples[2].add(qBlue(in), qBlue(out), w, true);
            colours.append({ in, out, w });
        }
        radial = radialAdjustment(index, covered, before, after, step, *parent);
    } else {
        // The colours of a covered layer are counted under the adjustments
        // drawn between it and this one: group g lies beneath the first g
        // of them (above, nearest last)
        QList<const QPsdAdjustmentLayerItem *> above;
        QList<QHash<QRgb, qint64>> groups(1);
        qint64 pixels = 0;
        QImage hidden(QSize((canvas.width() + step - 1) / step, (canvas.height() + step - 1) / step), QImage::Format_Grayscale8);
        hidden.fill(0);
        for (const QModelIndex &c : covered) {
            const auto *item = model()->layerItem(c);
            if (isAdjustment(item)) {
                above.append(static_cast<const QPsdAdjustmentLayerItem *>(item));
                groups.append(QHash<QRgb, qint64>());
                continue;
            }
            QHash<QRgb, qint64> &colours = groups.last();
            const QImage image = item->image().convertToFormat(QImage::Format_ARGB32);
            const QPoint origin = item->rect().topLeft();
            for (int y = 0; y < image.height(); ++y) {
                const int cy = origin.y() + y;
                if (cy < 0 || cy >= canvas.height() || cy % step != 0)
                    continue;
                const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
                uchar *hiddenLine = hidden.scanLine(cy / step);
                for (int x = 0; x < image.width(); ++x) {
                    const int cx = origin.x() + x;
                    if (cx < 0 || cx >= canvas.width() || cx % step != 0)
                        continue;
                    if (qAlpha(line[x]) == 0 || hiddenLine[cx / step])
                        continue;
                    if (qAlpha(line[x]) == 255)
                        hiddenLine[cx / step] = 1;
                    ++colours[line[x] | 0xFF000000u];
                    ++pixels;
                }
            }
        }
        // The covered colours (after the adjustments beneath) and a grey
        // ramp, as one N x 1 image through the adjustment model
        qsizetype total = 0;
        for (const auto &colours : std::as_const(groups))
            total += colours.size();
        QImage probe(int(total) + 256, 1, QImage::Format_ARGB32);
        QList<qint64> counts;
        counts.reserve(total);
        int n = 0;
        for (qsizetype g = 0; g < groups.size(); ++g) {
            if (groups.at(g).isEmpty())
                continue;
            QImage part(int(groups.at(g).size()), 1, QImage::Format_ARGB32);
            QRgb *partLine = reinterpret_cast<QRgb *>(part.scanLine(0));
            // In a fixed order, so the fit does not depend on the hash order
            QList<QRgb> keys = groups.at(g).keys();
            std::sort(keys.begin(), keys.end());
            for (int i = 0; i < keys.size(); ++i) {
                partLine[i] = keys.at(i);
                counts.append(groups.at(g).value(keys.at(i)));
            }
            for (qsizetype a = g - 1; a >= 0; --a)
                QtPsdGui::applyAdjustmentToImage(part, above.at(a));
            part = part.convertToFormat(QImage::Format_ARGB32);
            QRgb *line = reinterpret_cast<QRgb *>(probe.scanLine(0));
            std::copy_n(reinterpret_cast<const QRgb *>(part.constScanLine(0)), part.width(), line + n);
            n += part.width();
        }
        QRgb *line = reinterpret_cast<QRgb *>(probe.scanLine(0));
        for (int x = 0; x < 256; ++x)
            line[n + x] = qRgb(x, x, x);
        const QImage input = probe.copy();
        if (!QtPsdGui::applyAdjustmentToImage(probe, layer))
            return;
        probe = probe.convertToFormat(QImage::Format_ARGB32);
        const QRgb *in = reinterpret_cast<const QRgb *>(input.constScanLine(0));
        const QRgb *out = reinterpret_cast<const QRgb *>(probe.constScanLine(0));
        for (int i = 0; i < n; ++i) {
            const double w = counts.at(i) * 65536.0 / pixels;
            samples[0].add(qRed(in[i]), qRed(out[i]), w, true);
            samples[1].add(qGreen(in[i]), qGreen(out[i]), w, true);
            samples[2].add(qBlue(in[i]), qBlue(out[i]), w, true);
            colours.append({ in[i], out[i], w });
        }
        // The ramp weighs every input a little; with nothing covered it is
        // what the fit is judged on
        for (int x = 0; x < 256; ++x) {
            samples[0].add(x, qRed(out[n + x]), 1, pixels == 0);
            samples[1].add(x, qGreen(out[n + x]), 1, pixels == 0);
            samples[2].add(x, qBlue(out[n + x]), 1, pixels == 0);
        }
    }
    // Channels fitted on their own can tint a grey the adjustment keeps grey;
    // one stack for all three channels, fitted on all their samples, cannot.
    // Of the two, the one perceptually closer to the targets on the covered
    // colours is drawn, and only when it comes clearly closer than leaving
    // the adjustment out and does not look further from it.
    auto fit = lvglFitAdjustment(samples);
    if (!fit)
        return;
    const double identityCost = lvglAdjustmentCost(colours, std::nullopt);
    double cost = lvglAdjustmentCost(colours, *fit);
    LvglChannelSamples pooled;
    for (int x = 0; x < 256; ++x) {
        for (const auto &c : samples) {
            pooled.weight[x] += c.weight[x];
            pooled.sum[x] += c.sum[x];
            pooled.squares[x] += c.squares[x];
            pooled.low[x] = qMin(pooled.low[x], c.low[x]);
            pooled.high[x] = qMax(pooled.high[x], c.high[x]);
        }
    }
    if (!(samples[0] == samples[1] && samples[1] == samples[2])) {
        const auto neutral = lvglFitAdjustment({ pooled, pooled, pooled });
        if (neutral) {
            const double neutralCost = lvglAdjustmentCost(colours, *neutral);
            if (neutralCost < cost) {
                // judged on the per-channel targets, as the joint fit is
                const double identity = fit->identityError;
                fit = neutral;
                fit->identityError = identity;
                fit->error = lvglStackError(samples, *fit);
                cost = neutralCost;
            }
        }
    }
    if (radial && radial->cost < qMin(cost, identityCost)) {
        outputRadialAdjustment(layer, *radial, parent);
        drawnAdjustments.insert(layer);
        return; // adjustmentExact stays false: only sampled, as below
    }
    if (fit->identityError <= 0 || fit->error * 4 > fit->identityError * 3 || cost > identityCost)
        return;

    const QPsdAbstractLayerItem *clipBase = nullptr;
    if (layer->record().clipping() == QPsdLayerRecord::NonBase && !clippedNatively.contains(layer)) {
        const auto *gui = model()->guiLayerTreeItemModel();
        if (!gui)
            return;
        clipBase = model()->layerItem(model()->mapFromSource(gui->clippingMaskIndex(model()->mapToSource(index))));
        if (!clipBase)
            return;
    }

    const QImage weight = QtPsdGui::adjustmentWeightMask(layer, clipBase, canvasSize());
    bool fullWeight = true;
    bool binaryWeight = true;
    if (!weight.isNull()) {
        QRect box;
        const QRect scan = area & weight.rect();
        for (int y = scan.top(); y <= scan.bottom(); ++y) {
            const uchar *line = weight.constScanLine(y);
            int from = -1;
            int to = -1;
            for (int x = scan.left(); x <= scan.right(); ++x) {
                if (line[x] == 0)
                    continue;
                if (from < 0)
                    from = x;
                to = x;
            }
            if (from >= 0)
                box |= QRect(from, y, to - from + 1, 1);
        }
        area = box;
        for (int y = area.top(); y <= area.bottom(); ++y) {
            const uchar *line = weight.constScanLine(y);
            for (int x = area.left(); x <= area.right(); ++x) {
                fullWeight &= line[x] == 255;
                binaryWeight &= line[x] == 255 || line[x] == 0;
            }
        }
    }
    if (area.isEmpty())
        return;

    const QList<LvglStackStep> steps = lvglStackSteps(*fit);
    if (steps.isEmpty())
        return;

    QString maskName;
    if (!fullWeight) {
        maskName = u"adjustment_weight_%1"_s.arg(exportedMasks.size());
        exportedMasks.append({ maskName, weight.copy(area) });
    }
    for (const LvglStackStep &step : steps) {
        Element e;
        e.type = "lv_obj";
        outputRect(area, &e);
        const QRgb rgb = qRgb(step.color[0], step.color[1], step.color[2]);
        e.attributes.insert("style_bg_color", u"0x%1"_s.arg(rgb & 0xFFFFFF, 6, 16, QChar('0')));
        e.attributes.insert("style_bg_opa", "255");
        e.attributes.insert("style_border_width", "0");
        e.attributes.insert("style_radius", "0");
        e.attributes.insert("style_pad_all", "0");
        e.attributes.insert("scrollbar_mode", "off");
        e.attributes.insert("blend_mode", step.mode);
        if (!maskName.isEmpty())
            e.attributes.insert("style_bitmap_mask_src", maskName);
        parent->children.append(e);
    }
    drawnAdjustments.insert(layer);
    // A partial weight mixes each object of a stack on its own; Clarity/
    // Dehaze depends on the neighbourhood, which the fit only samples
    adjustmentExact = key != "clrd" && fit->maxError <= 1 && (steps.size() == 1 || binaryWeight);
}

// LVGL has no vector mask density below full or feather: an lv_obj (or an
// image layer's lv_image) only shows the hard mask shape, or none at all.
// Of a shape, whose vector mask is its geometry, both are composed natively
// where the fill is one colour without a stroke, effects or a blur:
// - density (outputMaskDensity): exactly, and not reported
// - feather of a box (outputMaskFeather): as LVGL's box shadow, whose blur is
//   not Photoshop's Gaussian to the last level, so it stays reported
// Otherwise, and for the base of a clipping group, whose box clips the group,
// the shape is drawn as outputShape() draws it, without them, and they are
// reported. An image layer is drawn as outputImage() draws it, with
// the whole vector mask left out and reported. Nothing is drawn into an
// image to imitate the soft mask.
//
// Returns false, leaving element untouched, when the layer has no such mask:
// the caller's native output (outputShape / outputImage) is used then.
bool QPsdExporterLvglPlugin::outputSoftVectorMask(const QModelIndex &index, Element *element) const
{
    const auto *item = model()->layerItem(index);
    if (!item)
        return false;
    const auto vm = item->vectorMask();
    const quint8 density = item->vectorMaskDensity();
    const double feather = item->vectorMaskFeather();
    if (vm.type == QPsdAbstractLayerItem::PathInfo::None || (density >= 255 && feather <= 0))
        return false;

    switch (item->type()) {
    case QPsdAbstractLayerItem::Shape:
        outputShape(index, element);
        // The base of a natively drawn clipping group stays the one box that
        // its clipped layers are clipped to (traverseChildren)
        if (!clippedLayers(index).isEmpty() && clipsToBox(index, *element)) {
            if (density < 255)
                reportUnsupported(item, u"vector mask density"_s);
            if (feather > 0)
                reportUnsupported(item, u"vector mask feather"_s);
            break;
        }
        if (feather > 0) {
            outputMaskFeather(index, element);
            reportUnsupported(item, u"vector mask feather"_s);
        }
        if (density < 255 && !outputMaskDensity(index, element))
            reportUnsupported(item, u"vector mask density"_s);
        break;
    case QPsdAbstractLayerItem::Image:
        reportUnsupported(item, u"vector mask"_s);
        outputImage(index, element);
        break;
    default:
        return false;
    }
    return true;
}

bool QPsdExporterLvglPlugin::hasOmittedClip(const QModelIndex &index) const
{
    for (QModelIndex i = index; i.isValid(); i = i.parent()) {
        const auto *item = model()->layerItem(i);
        if (!item)
            continue;
        if (item->record().clipping() == QPsdLayerRecord::NonBase && !clippedNatively.contains(item))
            return true;
        if (!item->layerMask().isNull()) {
            // Only a layer is clipped to a box (outputNativeMasks), no group
            const auto kind = lvglLayerMaskBox(item).kind;
            if (kind == LvglMaskBox::Other || (kind == LvglMaskBox::Box && i != index))
                return true;
        }
        // The vector mask of the shape itself is its geometry
        if (i != index && item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None)
            return true;
    }
    return false;
}

// Whether the shape layer is one colour without a stroke, effects or a blur
static bool lvglIsFlatShape(const QPsdAbstractLayerItem *item)
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item);
    return shape && shape->brush().style() == Qt::SolidPattern && shape->pen().style() == Qt::NoPen
        && lvglLayerEffects(item).isEmpty() && item->layerBlur() <= 0;
}

// Photoshop's vector mask density D: a fill layer covers the canvas, inside
// its mask with the layer's alpha a, outside it with ao = a * (1 - D). In
// LVGL that is the fill over the whole canvas with ao and, above it, the
// shape with as, chosen so that the two together give a inside:
//     1 - (1 - ao) * (1 - as) = a
// The two have one colour, so this is exact at any coverage of the shape's
// edge. element, the shape's object, becomes a plain lv_obj over the canvas
// that holds both and takes over its id (and its visibility and blend mode).
// Returns false, leaving element untouched, for a shape that is not flat, a
// blend mode drawn in several passes (which apply the opacity themselves), an
// interactive layer, whose touch area is the shape's box, and a layer whose
// clipping base or mask is left out: the fill would spill over the canvas.
bool QPsdExporterLvglPlugin::outputMaskDensity(const QModelIndex &index, Element *element) const
{
    const auto *item = model()->layerItem(index);
    const auto hint = model()->layerHint(index);
    const auto recipe = nativeBlendMode(index).recipe;
    if (!lvglIsFlatShape(item) || element->type.isEmpty() || (hint.interactive && !element->id.isEmpty())
        || (recipe != BlendForm::None && recipe != BlendForm::Single) || hasOmittedClip(index))
        return false;

    const QColor color = static_cast<const QPsdShapeLayerItem *>(item)->brush().color();
    const qreal inside = displayOpacity(item).value_or(1.0) * color.alphaF();
    const qreal outside = inside * (255 - item->vectorMaskDensity()) / 255.0;
    const qreal above = outside < 1 ? (inside - outside) / (1 - outside) : 0;

    const QRect canvas(QPoint(0, 0), canvasSize());
    const auto plain = [&](const QString &bgOpa) {
        Element e;
        e.type = "lv_obj";
        outputRect(canvas, &e);
        e.attributes.insert("style_bg_opa", bgOpa);
        e.attributes.insert("style_border_width", "0");
        e.attributes.insert("style_pad_all", "0");
        e.attributes.insert("style_radius", "0");
        e.attributes.insert("scrollbar_mode", "off");
        return e;
    };
    Element fill = plain(QString::number(qRound(outside * 255)));
    fill.attributes.insert("style_bg_color", u"0x%1"_s.arg(color.rgb() & 0xFFFFFF, 6, 16, QChar('0')));

    // The shape's own alpha stays in its fill
    const int opa = color.alphaF() > 0 ? qRound(above / color.alphaF() * 255) : 255;
    element->attributes.remove("style_opa");
    if (opa < 255)
        element->attributes.insert("style_opa", QString::number(opa));

    Element parent = plain(u"0"_s);
    parent.id = element->id;
    element->id.clear();
    parent.children.append(fill);
    parent.children.append(*element);
    *element = parent;
    return true;
}

// LVGL blurs a box shadow of width w with two box filters of w / 2: a
// triangle of variance w * w / 24, the Gaussian of Photoshop's feather
// (its sigma, in pixels) for w = sqrt(24) * feather.
constexpr double lvglFeatherShadowWidth = 4.898979;

// The feather of a flat box as the box shadow, in the fill's colour, of a child.
// LVGL leaves a shadow out under the object that casts it, so the child
// stands beside the box and its shadow is moved back over it. element becomes
// a plain lv_obj over all the blur reaches, which clips its child to that.
// Any other shape, a blur wider than the box (LVGL's corners would overlap),
// a blend mode drawn in several passes and an interactive layer, whose touch
// area is the shape's box, keep the hard edge.
void QPsdExporterLvglPlugin::outputMaskFeather(const QModelIndex &index, Element *element) const
{
    const auto *item = model()->layerItem(index);
    const auto hint = model()->layerHint(index);
    const auto recipe = nativeBlendMode(index).recipe;
    if (!lvglIsFlatShape(item) || element->type != "lv_obj"_L1 || !element->children.isEmpty()
        || (hint.interactive && !element->id.isEmpty())
        || (recipe != BlendForm::None && recipe != BlendForm::Single))
        return;
    const auto path = static_cast<const QPsdShapeLayerItem *>(item)->pathInfo();
    if (path.type != QPsdAbstractLayerItem::PathInfo::Rectangle
        && path.type != QPsdAbstractLayerItem::PathInfo::RoundedRectangle)
        return;
    // The mask's box as whole pixels, on the canvas
    const QPoint topLeft(qRound(path.rect.left()), qRound(path.rect.top()));
    const QSize size = QSize(qRound(path.rect.right()), qRound(path.rect.bottom()))
        - QSize(topLeft.x(), topLeft.y());
    const int width = qRound(lvglFeatherShadowWidth * item->vectorMaskFeather());
    if (width <= 0 || width > qMin(size.width(), size.height()))
        return;

    const int reach = width / 2 + 1;
    const int away = size.width() + width;
    Element caster;
    caster.type = "lv_obj";
    outputRect(QRect(QPoint(reach - away, reach), size), &caster);
    caster.attributes.insert("style_bg_color", element->attributes.value("style_bg_color"));
    caster.attributes.insert("style_bg_opa", "0");
    caster.attributes.insert("style_border_width", "0");
    caster.attributes.insert("style_radius", element->attributes.value("style_radius", u"0"_s));
    caster.attributes.insert("style_shadow_width", QString::number(width));
    caster.attributes.insert("style_shadow_offset_x", QString::number(away));
    caster.attributes.insert("style_shadow_color", element->attributes.value("style_bg_color"));
    caster.attributes.insert("style_shadow_opa", element->attributes.value("style_bg_opa"));

    outputRect(QRect(item->rect().topLeft() + topLeft, size).adjusted(-reach, -reach, reach, reach), element);
    element->attributes.remove("style_bg_color");
    element->attributes.insert("style_bg_opa", "0");
    element->attributes.insert("style_radius", "0");
    element->attributes.insert("style_pad_all", "0");
    element->attributes.insert("scrollable", "false");
    element->attributes.insert("scrollbar_mode", "off");
    element->children.append(caster);
}

// LVGL clips children to their parent's box, rounded by style_radius when
// style_clip_corner is set, and masks a parent's layer with the A8 image of
// style_bitmap_mask_src. A mask the layer's own output does not carry
// becomes such a clipping parent around element, a plain lv_obj that takes
// over its id (and, as element, its visibility and blend mode):
// - a layer mask of a shape or a label whose shown pixels are one rectangle,
//   a rounded rectangle or a circle (lvglLayerMaskBox): the parent's box is
//   that rectangle, with style_radius and style_clip_corner; an image layer
//   has its layer mask in its pixels, a shape's vector mask is its geometry
// - a hard vector mask (full density, no feather) of an image layer or a
//   label: a rectangle is the parent's box, a rounded rectangle or a circle
//   its box with style_radius and style_clip_corner, any other path is drawn
//   at run time with lv_draw_vector into an A8 buffer (LV_USE_VECTOR_GRAPHIC)
//   that masks the parent at the path's bounds. Without vector drawing the
//   parent clips to those bounds.
// No mask is written as an image. Photoshop draws layer effects around the
// masked pixels, which a clipping parent would cut: a layer with effects or
// a blur keeps its masks reported (reportOmissions), and so do soft vector
// masks and raster masks of any other shape.
void QPsdExporterLvglPlugin::outputNativeMasks(const QModelIndex &index, Element *element) const
{
    const auto *item = model()->layerItem(index);
    if (!item || element->type.isEmpty())
        return;
    const auto type = item->type();
    if (type != QPsdAbstractLayerItem::Shape && type != QPsdAbstractLayerItem::Text
        && type != QPsdAbstractLayerItem::Image)
        return;
    if (!lvglLayerEffects(item).isEmpty() || item->layerBlur() > 0)
        return;

    // element inside a plain lv_obj at box (canvas coordinates)
    const auto clip = [&](const QRect &box, int radius) -> Element & {
        Element parent;
        parent.type = "lv_obj";
        parent.id = element->id;
        element->id.clear();
        outputRect(box, &parent);
        parent.attributes.insert("style_bg_opa", "0");
        parent.attributes.insert("style_border_width", "0");
        parent.attributes.insert("style_pad_all", "0");
        parent.attributes.insert("style_radius", QString::number(radius));
        if (radius > 0)
            parent.attributes.insert("style_clip_corner", "true");
        parent.attributes.insert("scrollbar_mode", "off");
        if (element->attributes.contains("x") && element->attributes.contains("y")) {
            element->attributes.insert("x", QString::number(element->attributes.value("x").toInt() - box.x()));
            element->attributes.insert("y", QString::number(element->attributes.value("y").toInt() - box.y()));
        }
        parent.children.append(*element);
        *element = parent;
        return *element;
    };
    // Photoshop's vector coordinates as whole pixels
    const auto pixels = [](const QRectF &r) {
        return QRect(QPoint(qRound(r.left()), qRound(r.top())), QPoint(qRound(r.right()) - 1, qRound(r.bottom()) - 1));
    };

    // The vector mask, relative to the layer rect
    const auto vm = item->vectorMask();
    if (type != QPsdAbstractLayerItem::Shape && vm.type != QPsdAbstractLayerItem::PathInfo::None
        && item->vectorMaskDensity() >= 255 && item->vectorMaskFeather() <= 0) {
        const QPoint origin = item->rect().topLeft();
        switch (vm.type) {
        case QPsdAbstractLayerItem::PathInfo::Rectangle:
            if (!vm.rect.isEmpty()) {
                clip(pixels(vm.rect).translated(origin), 0);
                drawn.vectorMask = true;
            }
            break;
        case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
            if (!vm.rect.isEmpty()) {
                clip(pixels(vm.rect).translated(origin), qMax(0, qRound(vm.radius)));
                drawn.vectorMask = true;
            }
            break;
        case QPsdAbstractLayerItem::PathInfo::Path: {
            const QRect bounds = vm.path.boundingRect().toAlignedRect();
            if (vm.path.isEmpty() || bounds.isEmpty())
                break;
            // Not drawn into a buffer whose stride would overflow: the mask
            // stays reported as "vector mask" too (reportOmissions)
            if (bounds.width() > lvglMaxImageWidth) {
                reportUnsupported(item, u"image width over %1 px"_s.arg(lvglMaxImageWidth));
                break;
            }
            Element &parent = clip(bounds.translated(origin), 0);
            usesVector = true;
            const QPainterPath local = vm.path.translated(-bounds.topLeft());
            const int w = bounds.width();
            const int h = bounds.height();
            QStringList &out = parent.vector;
            out << u"lv_draw_buf_t * buf = lv_draw_buf_create(%1, %2, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);"_s.arg(w).arg(h);
            out << u"lv_draw_buf_t * mask = lv_draw_buf_create(%1, %2, LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO);"_s.arg(w).arg(h);
            out << u"if (buf != NULL && mask != NULL) {"_s;
            QStringList body;
            // The path's coverage, drawn on a canvas that is removed again
            body << u"lv_obj_t * canvas = lv_canvas_create($obj);"_s;
            body << u"lv_canvas_set_draw_buf(canvas, buf);"_s;
            body << u"lv_canvas_fill_bg(canvas, lv_color_black(), LV_OPA_TRANSP);"_s;
            body << u"lv_layer_t layer;"_s;
            body << u"lv_canvas_init_layer(canvas, &layer);"_s;
            body << u"lv_draw_vector_dsc_t * dsc = lv_draw_vector_dsc_create(&layer);"_s;
            body << u"lv_vector_path_t * path = lv_vector_path_create(LV_VECTOR_PATH_QUALITY_HIGH);"_s;
            lvglAppendVectorPath(&body, u"pts"_s, local);
            body << u"lv_draw_vector_dsc_set_fill_color(dsc, lv_color_white());"_s;
            body << u"lv_draw_vector_dsc_set_fill_opa(dsc, LV_OPA_COVER);"_s;
            if (vm.path.fillRule() == Qt::OddEvenFill)
                body << u"lv_draw_vector_dsc_set_fill_rule(dsc, LV_VECTOR_FILL_EVENODD);"_s;
            body << u"lv_draw_vector_dsc_add_path(dsc, path);"_s;
            body << u"lv_draw_vector(dsc);"_s;
            body << u"lv_vector_path_delete(path);"_s;
            body << u"lv_draw_vector_dsc_delete(dsc);"_s;
            body << u"lv_canvas_finish_layer(canvas, &layer);"_s;
            // Its alpha is the A8 mask
            body << u"for (int32_t y = 0; y < %1; y++) {"_s.arg(h);
            body << u"    const uint8_t * src = buf->data + y * buf->header.stride;"_s;
            body << u"    uint8_t * dst = mask->data + y * mask->header.stride;"_s;
            body << u"    for (int32_t x = 0; x < %1; x++)"_s.arg(w);
            body << u"        dst[x] = src[4 * x + 3];"_s;
            body << u"}"_s;
            body << u"lv_obj_delete(canvas);"_s;
            body << u"lv_draw_buf_destroy(buf);"_s;
            body << u"lv_obj_set_style_bitmap_mask_src($obj, mask, 0);"_s;
            body << u"lv_obj_add_event_cb($obj, qpsd_canvas_delete_cb, LV_EVENT_DELETE, mask);"_s;
            for (const QString &line : std::as_const(body))
                out << u"    "_s + line;
            out << u"} else {"_s;
            out << u"    if (buf != NULL)"_s;
            out << u"        lv_draw_buf_destroy(buf);"_s;
            out << u"    if (mask != NULL)"_s;
            out << u"        lv_draw_buf_destroy(mask);"_s;
            out << u"}"_s;
            drawn.vectorMask = true;
            break; }
        default:
            break;
        }
    }

    // The layer mask, in canvas coordinates
    if ((type == QPsdAbstractLayerItem::Shape || type == QPsdAbstractLayerItem::Text)
        && !item->layerMask().isNull()) {
        const LvglMaskBox mask = lvglLayerMaskBox(item);
        if (mask.kind == LvglMaskBox::RevealsAll) {
            drawn.layerMask = true;
        } else if (mask.kind == LvglMaskBox::Box) {
            clip(mask.box, mask.radius);
            drawn.layerMask = true;
        }
    }
}

// Photoshop's tracking of a run as LVGL letter space, in px
static qreal lvglLetterSpace(const QFont &f)
{
    if (f.letterSpacingType() == QFont::AbsoluteSpacing)
        return f.letterSpacing();
    if (f.letterSpacing() > 0.01)
        return (f.letterSpacing() - 100.0) / 100.0 * f.pointSizeF();
    return 0;
}

// Faux bold: LVGL has no synthetic emboldening of glyphs, but Photoshop's
// faux bold also widens each advance, and that part is letter space
// added to the run's tracking: max(1, round(size / 32)) px. Measured on the
// Photoshop composite of psd-zoo text/faux_bold (Roboto 30 px) and text/bold
// (Roboto Bold 36 px): 1 px raises them from 81.20 and 86.55 to 96.06 and
// 97.15, 2 px gives 85.09 and 92.94. Larger sizes are not in psd-zoo.
// The thicker strokes are not drawn and stay reported ("faux bold").
static int lvglFauxBoldSpace(const QPsdTextLayerItem::Run &run)
{
    if (!run.fauxBold)
        return 0;
    return qMax(1, qRound(run.font.pointSizeF() / 32.0));
}

// All Caps: Photoshop sets the capitals with the font's OpenType capital
// spacing (cpsp), which TinyTTF does not apply. psd-zoo text/all_caps
// (Roboto 36 px): the glyphs are as wide as LVGL's, but each one starts
// about 1.4 px further than the one before, as cpsp moves them (Qt's shaper:
// "ALL CAPS" 162.1 px plain, 171.0 px with cpsp). The extra advance per
// character, from the run's font with and without cpsp, is added to the
// letter space of the label or span when the run is drawn from its own font
// file (ownFont, ttfFace); the built-in Montserrat is wider than the font
// already, and the spacing would only push it further from Photoshop
// (all_caps: 77.01 with it, 83.77 without).
static qreal lvglCapsSpacing(const QPsdTextLayerItem::Run &run, bool ownFont)
{
    if (run.fontCaps != 2 || !ownFont)
        return 0;
    QString glyphs = run.text.toUpper();
    glyphs.remove(u'\n');
    glyphs.remove(u'\r');
    glyphs.remove(QChar(0x2029));
    glyphs = glyphs.trimmed();
    if (glyphs.isEmpty())
        return 0;
    QFont font = run.font;
    font.setPixelSize(qMax(1, qRound(run.font.pointSizeF())));
    QFont spaced = font;
    spaced.setFeature(QFont::Tag("cpsp"), 1);
    const qreal extra = QFontMetricsF(spaced).horizontalAdvance(glyphs) - QFontMetricsF(font).horizontalAdvance(glyphs);
    return extra > 0 ? extra / glyphs.size() : 0;
}

// A run's letter space in whole px as the label or span draws it: its
// tracking, for All Caps the capital spacing, and its faux bold
static int lvglRunLetterSpace(const QPsdTextLayerItem::Run &run, bool ownFont)
{
    return qRound(lvglLetterSpace(run.font) + lvglCapsSpacing(run, ownFont)) + lvglFauxBoldSpace(run);
}

// Small caps: the lower-case letters of a Small Caps run are drawn as
// capitals at this ratio of the run's size, the other characters at the full
// size. TinyTTF reads glyphs by code point only, so a font's own small-cap
// glyphs (OpenType smcp) are out of reach and capitals of the same height
// stand in for them. The ratio is measured on the Photoshop composite of
// psd-zoo text/small_caps (Roboto 36 px): the small capitals are 20.33 px
// high (20 full rows and a third), the capitals 25.59 px (OS/2 cap height
// 1456 of 2048 units), 20.33 / 25.59 = 0.794. (Photoshop's synthetic small
// caps of fonts without smcp, 70% by default, are not in psd-zoo.)
static constexpr qreal lvglSmallCapsRatio = 0.794;

// A Small Caps run with lower-case letters: drawn as spans of capitals at
// two sizes (outputTextSpans)
static bool lvglSmallCapsDrawn(const QPsdTextLayerItem::Run &run)
{
    return run.fontCaps == 1 && std::any_of(run.text.cbegin(), run.text.cend(), [](QChar c) { return c.isLower(); });
}

// A run's baseline shift in whole px as the label or span draws it
static int lvglBaselineShift(const QPsdTextLayerItem::Run &run)
{
    return qRound(run.baselineShift);
}

// Photoshop's text gamma. Photoshop does not blend the anti-aliased edges of
// text linearly in the document's color space but at gamma 1.45: the color
// for coverage c of the text color f on the backdrop b is
//   enc((c * lin(f)^(1/1.45) + (1 - c) * lin(b)^(1/1.45))^1.45)
// with the sRGB decoding lin and encoding enc. LVGL blends linearly,
// b + a * (f - b), so the coverage a that gives this color is
// (color - b) / (f - b), here the least squares fit over R, G and B. Dark
// text on white becomes lighter by it. Measured on the Photoshop composites of
// psd-zoo text/: align_center 93.11 to 97.71, anti_alias_sharp 93.06 to 99.33.
static QByteArray lvglTextGammaTable(const QColor &text, const QColor &backdrop)
{
    constexpr double gamma = 1.45;
    const auto lin = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    const auto enc = [](double v) { return v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055; };
    const std::array<double, 3> f = { text.red() / 255.0, text.green() / 255.0, text.blue() / 255.0 };
    const std::array<double, 3> b = { backdrop.red() / 255.0, backdrop.green() / 255.0, backdrop.blue() / 255.0 };
    double norm = 0;
    for (int i = 0; i < 3; ++i)
        norm += (f[i] - b[i]) * (f[i] - b[i]);
    QByteArray table(256, Qt::Uninitialized);
    for (int c = 0; c < 256; ++c) {
        const double coverage = c / 255.0;
        double a = coverage;
        if (norm > 0) {
            double sum = 0;
            for (int i = 0; i < 3; ++i) {
                const double mixed = coverage * std::pow(lin(f[i]), 1 / gamma)
                    + (1 - coverage) * std::pow(lin(b[i]), 1 / gamma);
                sum += (enc(std::pow(mixed, gamma)) - b[i]) * (f[i] - b[i]);
            }
            a = sum / norm;
        }
        table[c] = char(qBound(0, qRound(a * 255), 255));
    }
    return table;
}

// A width, px, no line of the runs' text reaches, so that none is broken: the
// box of the text is no measure for it where a rotation, a scale or the
// vertical direction of the text is left out or drawn as a transform.
static int lvglUnbrokenWidth(const QList<QPsdTextLayerItem::Run> &runs, bool ownFont)
{
    constexpr qreal widestGlyph = 1.25; // of the font size
    qreal widest = 0;
    qreal width = 0;
    for (const auto &run : runs) {
        const qreal advance = widestGlyph * run.font.pointSizeF() + qMax(0, lvglRunLetterSpace(run, ownFont));
        for (const QChar c : run.text) {
            width = c == u'\n' ? 0 : width + advance;
            widest = qMax(widest, width);
        }
    }
    return qCeil(widest);
}

// Runs that differ in size, color, letter space, decoration, baseline shift
// or drawn slant, and Small Caps runs with lower-case letters, need an lv_spangroup
// (LV_USE_SPAN) with one styled span per run; runs of one style are one
// lv_label. Runs of white space alone (paragraph ends) do not count.
static bool lvglRunsNeedSpans(const QList<QPsdTextLayerItem::Run> &runs, bool ownFont)
{
    const QPsdTextLayerItem::Run *first = nullptr;
    for (const auto &run : runs) {
        if (run.text.trimmed().isEmpty())
            continue;
        if (lvglSmallCapsDrawn(run))
            return true;
        if (first && lvglBaselineShift(run) != lvglBaselineShift(*first))
            return true;
        if (!first) {
            first = &run;
            continue;
        }
        if (run.font.pointSizeF() != first->font.pointSizeF() || run.color != first->color
            || lvglRunLetterSpace(run, ownFont) != lvglRunLetterSpace(*first, ownFont)
            || run.underline != first->underline || run.strikethrough != first->strikethrough
            || (ownFont && run.fauxItalic != first->fauxItalic)) {
            return true;
        }
    }
    return false;
}

// Whether a code point makes one glyph with its neighbors: the joiner, skin
// tones, regional indicators (flags), the keycap and the tags of subdivision flags
static bool lvglJoinsEmoji(char32_t c)
{
    return c == 0x200D || c == 0x20E3 || (c >= 0x1F3FB && c <= 0x1F3FF) || (c >= 0x1F1E6 && c <= 0x1F1FF)
        || (c >= 0xE0020 && c <= 0xE007F);
}

// Whether a font's PostScript name is that of the regular face of family
static bool lvglIsFontOfFamily(const QString &postScriptName, const QString &family)
{
    QString name = postScriptName;
    if (name.endsWith("-Regular"_L1, Qt::CaseInsensitive))
        name.chop(8);
    return !name.isEmpty() && name.compare(QString(family).remove(u' '), Qt::CaseInsensitive) == 0;
}

// lv_label draws one font, one color, one letter space and one text
// decoration with a built-in Montserrat (even sizes 8..48 px) and LVGL's
// 4 bpp anti-aliasing; an lv_spangroup draws those per run. Every other text
// attribute is left out and reported; the text itself is never drawn as an
// image.
void QPsdExporterLvglPlugin::reportTextOmissions(const QPsdTextLayerItem *text, const LvglListLayout &list) const
{
    const auto isEmoji = [](char32_t c) {
        return (c >= 0x1F000 && c <= 0x1FAFF) || (c >= 0x2600 && c <= 0x27BF);
    };
    QStringList omitted;
    const auto omit = [&omitted](const QString &attribute) {
        if (!omitted.contains(attribute))
            omitted.append(attribute);
    };
    // A measured warp of text in a font file is drawn as Photoshop draws it
    // (outputText, <base>_warp_mesh); every other warp is approximated or
    // left out
    if (text->isWarped()) {
        const auto mesh = warpMeshDrawn(text, list);
        if (!mesh || !lvglWarpMeasured(mesh->warp))
            omit(u"text warp"_s);
    }
    if (!text->textPath().isEmpty())
        omit(u"text on path"_s);
    if (text->orientation() == Qt::Vertical)
        omit(u"vertical text"_s);
    // Rotation and scale are label transforms (applyTextTransform)
    const LvglTextTransform transform = lvglTextTransform(text);
    if (transform.rotationOmitted)
        omit(u"text transform rotation"_s);
    if (transform.transformOmitted)
        omit(u"text transform"_s);
    const auto aa = text->antiAliasMethod();
    if (aa == QPsdTextLayerItem::AntiAliasMethod::None)
        omit(u"anti-aliasing None"_s);
    else if (aa == QPsdTextLayerItem::AntiAliasMethod::Strong)
        omit(u"anti-aliasing Strong"_s);

    const auto runs = text->runs();
    if (runs.isEmpty()) {
        for (const QString &attribute : std::as_const(omitted))
            reportUnsupported(text, attribute);
        return;
    }
    const auto &first = runs.first();
    for (const auto &run : runs) {
        // The run's own font file is drawn by TinyTTF at its whole pixel
        // size, with the file's weight and slant (runFont)
        const qreal size = run.font.pointSizeF();
        const int whole = qRound(size);
        const TtfFace face = whole > 0 ? ttfFace(run.font) : TtfFace {};
        const bool colorEmoji = emojiDrawn(text, run);
        // Without a file, only the built-in Montserrat fonts are there; any
        // other family is drawn with Montserrat. The PSD's own font name
        // counts too, for hosts where Montserrat is not installed.
        if (!face.isValid() && !(colorEmoji && lvglIsFontOfFamily(run.originalFontName, run.font.family()))
            && run.font.family().compare("Montserrat"_L1, Qt::CaseInsensitive) != 0
            && run.originalFontName.compare("Montserrat"_L1, Qt::CaseInsensitive) != 0
            && !run.originalFontName.startsWith("Montserrat-"_L1, Qt::CaseInsensitive)) {
            omit(u"font family %1"_s.arg(run.originalFontName.isEmpty() ? run.font.family() : run.originalFontName));
        }
        if (qAbs(size - whole) > 0.001
            || (!face.isValid() && !colorEmoji && (whole % 2 != 0 || whole < 8 || whole > maxMontserratSize)))
            omit(u"font size %1"_s.arg(size));
        if (run.font.bold() && !(face.isValid() && face.weightMatches))
            omit(u"font weight bold"_s);
        if (run.font.italic() && !(face.isValid() && face.slantMatches))
            omit(u"font style italic"_s);
        if (run.fauxBold)
            omit(u"faux bold"_s);
        // The glyphs of the run's own font file are slanted by the font
        // wrapper (shiftedFont); a built-in Montserrat is not
        if (run.fauxItalic && !face.isValid())
            omit(u"faux italic"_s);
        // Small caps are spans of capitals at lvglSmallCapsRatio of the size
        // (outputTextSpans), drawn at the nearest whole pixel size
        if (lvglSmallCapsDrawn(run)) {
            const qreal small = size * lvglSmallCapsRatio;
            const int wholeSmall = qRound(small);
            if (qAbs(small - wholeSmall) > 0.001
                || (!face.isValid() && (wholeSmall % 2 != 0 || wholeSmall < 8 || wholeSmall > maxMontserratSize)))
                omit(u"font size %1"_s.arg(small));
        }
        if (transform.glyphScaleOmitted)
            omit(u"glyph scale"_s);
        // A shift is the label's offset or the span's shifted font, in whole
        // pixels and across the line, so not for vertical text
        if (qAbs(run.baselineShift) > 0.001
            && (lvglBaselineShift(run) == 0 || text->orientation() == Qt::Vertical))
            omit(u"baseline shift"_s);
        // LVGL aligns lines left, right or centered; it does not stretch
        // them to the box (Justify Left/Center/Right/All, drawn left)
        if ((run.alignment & Qt::AlignHorizontal_Mask) == Qt::AlignJustify || run.justifyAll)
            omit(u"text justification"_s);
        // Drawn beside the text (outputListMarker) unless the list's indent
        // or the marker itself cannot be
        if (!run.listMarker.isEmpty()
            && std::none_of(list.markers.cbegin(), list.markers.cend(), [&](const LvglListLayout::Marker &marker) {
                   return marker.drawn && &runs.at(marker.run) == &run; }))
            omit(u"list marker"_s);
        for (const char32_t c : run.text.toUcs4()) {
            // LVGL draws the code points one by one: the parts of a sequence
            // (joined emoji, skin tones, flags, keycaps) stand side by side
            if (colorEmoji ? lvglJoinsEmoji(c) : isEmoji(c)) {
                omit(u"color emoji glyphs"_s);
                break;
            }
        }
        // A span group (lvglRunsNeedSpans) draws each run's size, color,
        // letter space and decoration; alignment and line space are one per
        // text
        if (run.alignment != first.alignment || run.lineHeight != first.lineHeight)
            omit(u"mixed run styles"_s);
        // Tracking below half a pixel does not reach the label or span
        {
            const qreal ls = lvglLetterSpace(run.font);
            if (qAbs(ls) > 0.01 && qRound(ls) == 0)
                omit(u"tracking"_s);
        }
    }
    for (const QString &attribute : std::as_const(omitted))
        reportUnsupported(text, attribute);
}

// LVGL draws a transformed object into a layer and turns and scales it about
// style_transform_pivot (relative to the object's top left). The pivot is
// the point of the first baseline that Photoshop puts on the text origin:
// the left end, the middle or the right end by the alignment. The element
// is moved so that this point lies on the origin, where the transform keeps
// it; the glyphs then fan out from it as Photoshop's do (psd-zoo
// text/rotated, horizontal_scale and vertical_scale).
void QPsdExporterLvglPlugin::applyTextTransform(const QPsdTextLayerItem *text, Element *element) const
{
    auto &attrs = element->attributes;
    if (element->type.isEmpty() || !attrs.contains("y"_L1)
        || text->textType() != QPsdTextLayerItem::TextType::PointText)
        return;
    const LvglTextTransform t = lvglTextTransform(text);
    if (!t.drawn)
        return;

    const QPointF origin = text->textOrigin();
    // outputText put the first baseline on the origin's y
    const int baselineFromTop = qRound(origin.y()) - attrs.value("y"_L1).toInt();
    const QString align = attrs.value("style_text_align"_L1);
    int pivotX = 0;
    if (align == "center"_L1 || align == "right"_L1) {
        // A box wide enough for the unscaled line, whatever the rotation
        // (bounds() is the document box of the turned text)
        const QRectF b = text->bounds();
        const int width = 2 * qCeil(std::hypot(b.width(), b.height()) / qMin(1.0, t.scaleX));
        attrs.insert("width", QString::number(width));
        pivotX = align == "center"_L1 ? width / 2 : width;
    }
    attrs.insert("x", QString::number(qRound(origin.x()) - pivotX));

    int rotation = qRound(t.rotation * 10) % 3600;
    if (rotation < 0)
        rotation += 3600;
    if (rotation != 0)
        attrs.insert("style_transform_rotation", QString::number(rotation));
    const int scaleX = qRound(t.scaleX * 256);
    const int scaleY = qRound(t.scaleY * 256);
    if (scaleX != 256)
        attrs.insert("style_transform_scale_x", QString::number(scaleX));
    if (scaleY != 256)
        attrs.insert("style_transform_scale_y", QString::number(scaleY));
    attrs.insert("style_transform_pivot_x", QString::number(pivotX));
    attrs.insert("style_transform_pivot_y", QString::number(baselineFromTop));
}

// Whether the font of the run's text has the bullet itself
static bool lvglTextFontHasBullet(const QPsdTextLayerItem::Run &run)
{
    QFont font = run.font;
    font.setPixelSize(qMax(1, qRound(run.font.pointSizeF())));
    return QRawFont::fromFont(font).supportsCharacter(run.listMarker.at(0));
}

// Width of the marker of a list item run at the whole pixel size of its
// font. The column of a bullet is as wide as the bullet of the text's own
// font or, where that has none (Roboto has no U+25AA and U+25E6), as the one
// of Times New Roman, from which Photoshop then takes it: 717 and 726 of 2048
// units (as QPsdTextItem, measured on psd-zoo text/list_bullet* and
// list_nested).
static qreal lvglListMarkerAdvance(const QPsdTextLayerItem::Run &run)
{
    const auto metrics = [](QFont font, qreal size) {
        font.setPixelSize(qMax(1, qRound(size)));
        font.setHintingPreference(QFont::PreferNoHinting);
        return QFontMetricsF(font);
    };
    const qreal size = run.listMarkerFont.pointSizeF();
    if (!run.listBullet)
        return metrics(run.listMarkerFont, size).horizontalAdvance(run.listMarker);
    const QChar bullet = run.listMarker.at(0);
    if (lvglTextFontHasBullet(run)) {
        QFont font = run.font;
        font.setLetterSpacing(QFont::AbsoluteSpacing, 0);
        return metrics(font, run.font.pointSizeF()).horizontalAdvance(bullet);
    }
    switch (bullet.unicode()) {
    case 0x2022:
        return 717.0 / 2048.0 * size;
    case 0x25AA:
    case 0x25E6:
        return 726.0 / 2048.0 * size;
    default:
        break;
    }
    // Photoshop draws other bullets about as wide as U+2022
    const QFontMetricsF fm = metrics(run.listMarkerFont, size);
    return qMin(fm.horizontalAdvance(run.listMarker), fm.horizontalAdvance(QChar(0x2022)));
}

// List paragraphs: Photoshop indents every line of a list item by the
// widest marker of its list plus the list gap, from the paragraph start for a
// top-level list; a nested list starts where the enclosing list's text
// starts for bullets, one gap after the enclosing marker for numbered lists
// (the geometry of the Flutter exporter). Centered text moves right by the
// same indent. The layout is empty when the text is no list or the indent is
// not drawn: only left-aligned or, in point text of one indent, centered
// horizontal text that is not transformed, warped or on a path, and in
// paragraph text only one indent for all paragraphs (the box wraps every line
// at the same width).
static LvglListLayout lvglListLayout(const QPsdTextLayerItem *text, bool transformed)
{
    const auto runs = text->runs();
    if (runs.isEmpty() || transformed || text->orientation() != Qt::Horizontal || text->isWarped()
        || !text->textPath().isEmpty())
        return {};
    if (std::none_of(runs.cbegin(), runs.cend(), [](const QPsdTextLayerItem::Run &run) { return run.listId >= 0; }))
        return {};
    const bool paragraph = text->textType() == QPsdTextLayerItem::TextType::ParagraphText;
    const auto alignment = [](const QPsdTextLayerItem::Run &run) {
        return run.alignment & Qt::AlignHorizontal_Mask & ~Qt::AlignAbsolute;
    };
    LvglListLayout layout;
    layout.centered = !paragraph && alignment(runs.first()) == Qt::AlignHCenter;
    for (const auto &run : runs) {
        if (alignment(run) != (layout.centered ? Qt::AlignHCenter : Qt::AlignLeft))
            return {};
    }
    struct Geometry { qreal widest = 0; qreal markerX = 0; qreal textX = 0; bool bullet = false; bool placed = false; };
    QHash<int, Geometry> lists;
    for (const auto &run : runs) {
        if (run.listId < 0)
            continue;
        auto &g = lists[run.listId];
        g.bullet = run.listBullet;
        if (!run.listMarker.isEmpty())
            g.widest = std::max(g.widest, lvglListMarkerAdvance(run));
    }
    for (const auto &run : runs) {
        if (run.listId < 0 || lists[run.listId].placed)
            continue;
        auto &g = lists[run.listId];
        const auto parent = lists.constFind(run.listParentId);
        if (parent != lists.constEnd() && parent->placed)
            g.markerX = parent->markerX + run.listGap + (parent->bullet ? parent->widest : 0);
        g.textX = g.markerX + g.widest + run.listGap;
        g.placed = true;
    }
    for (qsizetype i = 0; i < runs.size(); ++i) {
        const auto &run = runs.at(i);
        const Geometry g = lists.value(run.listId);
        layout.indents.append(run.listId >= 0 ? qRound(g.textX) : 0);
        if (run.listId >= 0 && !run.listMarker.isEmpty())
            layout.markers.append({ i, g.markerX, g.textX, lvglListMarkerAdvance(run), false });
    }
    const auto &indents = layout.indents;
    if ((paragraph || layout.centered)
        && std::any_of(indents.cbegin(), indents.cend(), [&](int i) { return i != indents.first(); }))
        return {};
    if (std::all_of(indents.cbegin(), indents.cend(), [](int i) { return i == 0; }))
        return {};
    return layout;
}

// The marker of a list item as a run of its own: upright, at its own weight
// and on the unshifted base line, as QPsdTextItem draws it
static QPsdTextLayerItem::Run lvglListMarkerRun(const QPsdTextLayerItem::Run &run)
{
    QPsdTextLayerItem::Run marker = run;
    marker.text = run.listMarker;
    marker.font = run.listBullet ? run.font : run.listMarkerFont;
    marker.fontCaps = 0;
    marker.fauxBold = false;
    marker.fauxItalic = false;
    marker.underline = false;
    marker.strikethrough = false;
    marker.baselineShift = 0;
    return marker;
}

static QtPsdGui::BulletShape lvglBulletShape(const QPsdTextLayerItem::Run &run)
{
    if (!run.listBullet)
        return {};
    const bool bold = run.fauxBold || run.font.bold() || run.originalFontName.contains("Bold"_L1, Qt::CaseInsensitive);
    return QtPsdGui::bulletShape(run.listMarker.at(0), run.listMarkerFont.pointSizeF(), bold);
}

bool QPsdExporterLvglPlugin::listMarkerDrawn(const QPsdTextLayerItem *text, qsizetype index) const
{
    const auto runs = text->runs();
    // A line of a span group is not found at run time (<base>_place_marker),
    // which wrapped and centered lines need
    if ((text->textType() == QPsdTextLayerItem::TextType::ParagraphText
         || (runs.first().alignment & Qt::AlignHorizontal_Mask) == Qt::AlignHCenter)
        && runsNeedSpans(text, runs))
        return false;
    // An item without text has no line
    QString item;
    for (qsizetype i = index; i < runs.size() && !item.contains(u'\n'); ++i)
        item += runs.at(i).text;
    if (item.section(u'\n', 0, 0).trimmed().isEmpty())
        return false;
    const auto &run = runs.at(index);
    if (lvglBulletShape(run).kind != QtPsdGui::BulletShapeKind::None)
        return true;
    // Any other marker is text in the font of the item's text, which has to
    // have its characters; the built-in Montserrat has those of ASCII
    if (ttfFace(run.font).isValid()) {
        QFont font = run.font;
        font.setPixelSize(qMax(1, qRound(run.font.pointSizeF())));
        const QRawFont raw = QRawFont::fromFont(font);
        return std::all_of(run.listMarker.cbegin(), run.listMarker.cend(), [&](QChar c) { return raw.supportsCharacter(c); });
    }
    return std::all_of(run.listMarker.cbegin(), run.listMarker.cend(), [](QChar c) {
        return c.unicode() >= 0x20 && c.unicode() < 0x7f; });
}

// Photoshop's bullets are small shapes (QtPsdGui::bulletShape) centered in
// their column: a plain lv_obj, round, square or with a round border. A number
// or letter is an lv_label in the font of the item's text.
QPsdExporterLvglPlugin::Element QPsdExporterLvglPlugin::outputListMarker(
        const QModelIndex &textIndex, const QPsdTextLayerItem::Run &run, qreal x, qreal column, int baseline) const
{
    const auto *text = static_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    QColor color = run.color;
    const qreal alpha = glyphPaint(text, &color) * run.color.alphaF();
    const QString colorValue = u"0x%1"_s.arg(color.rgb() & 0xFFFFFF, 6, 16, QChar('0'));
    const QString opa = QString::number(qRound(alpha * 255));

    Element marker;
    marker.note = u"list marker"_s;
    const QtPsdGui::BulletShape shape = lvglBulletShape(run);
    if (shape.kind != QtPsdGui::BulletShapeKind::None) {
        const int size = qMax(1, qRound(shape.size));
        const QPointF center(x + column / 2 + shape.dx, baseline + shape.dy);
        outputPlainBox(QRect(qRound(center.x() - size / 2.0), qRound(center.y() - size / 2.0), size, size), &marker);
        marker.attributes.insert("clickable", "false");
        if (shape.kind != QtPsdGui::BulletShapeKind::Square)
            marker.attributes.insert("style_radius", "LV_RADIUS_CIRCLE");
        if (shape.kind == QtPsdGui::BulletShapeKind::Ring) {
            marker.attributes.insert("style_border_width", QString::number(qMax(1, qRound(shape.stroke))));
            marker.attributes.insert("style_border_color", colorValue);
            marker.attributes.insert("style_border_opa", opa);
        } else {
            marker.attributes.insert("style_bg_color", colorValue);
            marker.attributes.insert("style_bg_opa", opa);
        }
        return marker;
    }

    const auto markerRun = lvglListMarkerRun(run);
    const RunFont font = runFont(markerRun);
    marker.type = "lv_label";
    marker.attributes.insert("x", QString::number(qRound(x)));
    marker.attributes.insert("y", QString::number(baseline - (font.metrics.lineHeight - font.metrics.baseLine)));
    marker.attributes.insert("width", "LV_SIZE_CONTENT"_L1);
    marker.attributes.insert("height", QString::number(font.metrics.lineHeight));
    marker.attributes.insert("long_mode", "LV_LABEL_LONG_MODE_CLIP"_L1);
    marker.attributes.insert("text", run.listMarker);
    marker.attributes.insert("style_text_color", colorValue);
    if (alpha < 1.0)
        marker.attributes.insert("style_text_opa", opa);
    marker.attributes.insert("style_text_font",
                             shiftedFont(font.value, 0, false,
                                         glyphTable(text, markerRun, font, color, flatBackdrop(textIndex))));
    if (const int space = lvglRunLetterSpace(markerRun, ttfFace(markerRun.font).isValid()); space != 0)
        marker.attributes.insert("style_text_letter_space", QString::number(space));
    return marker;
}

// Whether the generated <base>_warp_mesh draws the text's line, as far as the
// export knows (a host's heap, or a font file it cannot load, it does not):
// - a warp with the mesh's geometry and plain glyphs (lvglWarpMesh);
// - one label: not list paragraphs (outputTextParts) and not a span group
//   (runsNeedSpans, as Small Caps with lower-case letters are), neither of
//   which is warped at all;
// - the run's font file is exported, with a Unicode character map, which is
//   what TinyTTF (stb_truetype) reads;
// - the file has a glyph for every character of the label's text. For a
//   character it lacks, or one TinyTTF gives no box (below U+0020, U+200C,
//   U+F8FF), the helper draws none of the line and <base>_warp_text places
//   whole glyphs instead;
// - the warped line stays within what the helper takes as a box to draw
//   (4096 px, 16384 px from the label), also where the horizontal distortion
//   carries it out of the patch (up to 8 times the control points' extent).
std::optional<QPsdExporterLvglPlugin::WarpMesh> QPsdExporterLvglPlugin::warpMeshDrawn(
        const QPsdTextLayerItem *text, const LvglListLayout &list) const
{
    if (!list.indents.isEmpty())
        return std::nullopt;
    const auto warp = lvglWarpMesh(text);
    const auto runs = text->runs();
    if (!warp || runsNeedSpans(text, runs))
        return std::nullopt;
    const auto &run = runs.first();
    const TtfFace face = ttfFace(run.font);
    const QString fontValue = runFont(run).value;
    const auto font = std::find_if(exportedFonts.cbegin(), exportedFonts.cend(), [&](const ExportedFont &exported) {
        return "ttf "_L1 + exported.variable == fontValue;
    });
    if (!face.isValid() || font == exportedFonts.cend() || font->fileName != face.fileName)
        return std::nullopt;

    const QRawFont raw(face.path, qMax(1, font->size));
    if (!raw.isValid())
        return std::nullopt;
    // The subtables stb_truetype takes: Unicode, or Microsoft's Unicode BMP
    // or full repertoire
    const QByteArray cmap = raw.fontTable("cmap");
    bool unicode = false;
    if (cmap.size() >= 4) {
        const int tables = qFromBigEndian<quint16>(cmap.constData() + 2);
        for (int i = 0; i < tables && 4 + 8 * (i + 1) <= cmap.size(); ++i) {
            const int platform = qFromBigEndian<quint16>(cmap.constData() + 4 + 8 * i);
            const int encoding = qFromBigEndian<quint16>(cmap.constData() + 4 + 8 * i + 2);
            unicode = unicode || platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10));
        }
    }
    if (!unicode)
        return std::nullopt;
    // The label's text (outputTextRuns)
    const QString drawn = (run.fontCaps == 2 ? run.text.toUpper() : run.text).trimmed();
    const auto letters = drawn.toUcs4();
    if (letters.isEmpty())
        return std::nullopt;
    for (const char32_t letter : letters) {
        if (letter < 0x20 || letter == 0x200C || letter == 0xF8FF || !raw.supportsCharacter(letter))
            return std::nullopt;
    }

    const qreal reach = qFuzzyIsNull(warp->horizontalDistortion()) ? 2.0 : 8.0;
    QRectF extent;
    for (const QPointF &point : warp->controlPoints())
        extent |= QRectF(point, QSizeF(1, 1));
    const QRectF box = warp->box();
    if (extent.width() * reach > 4096 || extent.height() * reach > 4096
        || qMax(extent.right() - box.left(), box.right() - extent.left()) * reach > 16384 - 4096
        || qMax(extent.bottom() - box.top(), box.bottom() - extent.top()) * reach > 16384 - 4096)
        return std::nullopt;
    return WarpMesh { *warp, *font };
}

bool QPsdExporterLvglPlugin::outputText(const QModelIndex &textIndex, Element *element) const
{
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    const auto hint = model()->layerHint(textIndex);
    // On every return: the element is finished, rotate and scale it
    struct TransformAtEnd {
        const QPsdExporterLvglPlugin *plugin; const QPsdTextLayerItem *text; Element *element;
        bool room;
        ~TransformAtEnd()
        {
            plugin->applyTextTransform(text, element);
            if (room)
                plugin->addSlantRoom(text, text->runs(), element);
        }
    // The touch area of an interactive layer takes the place of its text
    // (traverseTree) and is exactly its box: no room beside it
    } transformAtEnd { this, text, element, !(hint.interactive && !toSnakeCase(hint.id).isEmpty()) };

    LvglListLayout list = lvglListLayout(text, lvglTextTransform(text).drawn);
    for (auto &marker : list.markers)
        marker.drawn = listMarkerDrawn(text, marker.run);
    reportTextOmissions(text, list);
    // Asked before the element is made, as reportTextOmissions asked
    const auto mesh = warpMeshDrawn(text, list);

    if (list.indents.isEmpty()) {
        if (!outputTextRuns(textIndex, text->runs(), element))
            return false;
        // Warped text: the label's glyphs are placed along the warp at run
        // time (<base>_warp_text). The box and the baseline are given from
        // the label's top left, so they move with it.
        const auto warp = lvglTextWarp(text);
        auto &attrs = element->attributes;
        if (warp && element->type == "lv_label"_L1 && attrs.contains("x"_L1) && attrs.contains("y"_L1)) {
            const qreal x = attrs.value("x"_L1).toInt();
            const qreal y = attrs.value("y"_L1).toInt();
            const QRectF box = text->bounds();
            const auto f = [](qreal v) { return QString::number(qRound64(v * 1000) / 1000.0 + 0.0, 'f', 3) + u'f'; };
            attrs.insert("warp_text", QStringList {
                QString::number(warp->style), f(warp->bend), f(warp->horizontal), f(warp->vertical),
                f(box.x() - x), f(box.y() - y), f(box.width()), f(box.height()),
                f(text->textOrigin().y() - y) }.join(", "_L1));
            usesWarpText = true;
            // With the text's font file, the glyphs are bent and sheared by
            // the warp itself (<base>_warp_mesh): the control points of
            // QPsdTextWarp's patch, from the label's top left like the box.
            // The helper above stays for a host that cannot load the file.
            if (mesh) {
                const QTransform toLabel = text->transform() * QTransform::fromTranslate(-x, -y);
                QStringList points;
                for (const QPointF &point : mesh->warp.controlPoints()) {
                    const QPointF p = toLabel.map(point);
                    points << f(p.x()) << f(p.y());
                }
                const QRectF meshBox = toLabel.mapRect(mesh->warp.box());
                attrs.insert("warp_mesh_font", mesh->font.fileName);
                attrs.insert("warp_mesh_points", points.join(", "_L1));
                attrs.insert("warp_mesh", QStringList {
                    QString::number(mesh->font.size), f(qBound(-1.0, mesh->warp.horizontalDistortion() / 100.0, 1.0)),
                    u"warp"_s, f(meshBox.x()), f(meshBox.y()), f(meshBox.width()), f(meshBox.height()),
                    f(toLabel.map(QPointF(0, 0)).y()) }.join(", "_L1));
                usesWarpMesh = true;
            }
        } else if (mesh && lvglWarpMeasured(mesh->warp)) {
            // Not the label warpMeshDrawn counted on: the warp is not drawn
            // and was not reported
            reportUnsupported(text, u"text warp"_s);
        }
        return true;
    }
    return outputTextParts(textIndex, list, element);
}

// List paragraphs: the layer is a plain lv_obj with one label or span group
// per run of consecutive paragraphs at one indent (nested lists, or plain
// paragraphs and list items in one text, have several), each at its indent and
// its first baseline where Photoshop's leading puts it, and the markers of the
// items (outputListMarker) on the lines of that text. Where a line starts is
// known here for left-aligned point text; LVGL tells it at run time where it
// wraps or centers the lines (<base>_place_marker).
bool QPsdExporterLvglPlugin::outputTextParts(const QModelIndex &textIndex, const LvglListLayout &list, Element *element) const
{
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    const auto runs = text->runs();
    const QList<int> &indents = list.indents;
    const bool paragraph = text->textType() == QPsdTextLayerItem::TextType::ParagraphText;
    const QRect rect = computeTextBounds(text);
    const auto leadingOf = [](const QPsdTextLayerItem::Run &run) {
        return run.lineHeight > 0 ? run.lineHeight : run.autoLeading * run.font.pointSizeF();
    };
    const auto isBreak = [](QChar c) { return c == u'\n' || c == u'\r' || c == QChar(0x2029); };

    QList<Element> parts;
    QList<Element> markers;
    qreal baselineOffset = 0; // from the first baseline to the part's first line
    qsizetype start = 0;
    while (start < runs.size()) {
        qsizetype end = start + 1;
        while (end < runs.size() && indents.at(end) == indents.at(start))
            ++end;
        const QList<QPsdTextLayerItem::Run> partRuns = runs.mid(start, end - start);
        // The part's text is drawn without the white space around it: line
        // breaks before its first glyph move it down
        qreal partOffset = baselineOffset;
        bool glyphSeen = false;
        int breaks = 0;          // in the part so far
        int breaksBefore = 0;    // before its first glyph
        QList<int> breaksAt;     // at the start of each run
        for (qsizetype i = start; i < end; ++i) {
            const QString &t = runs.at(i).text;
            breaksAt.append(breaks);
            for (qsizetype c = 0; c < t.size(); ++c) {
                if (isBreak(t.at(c))) {
                    if (t.at(c) == u'\r' && c + 1 < t.size() && t.at(c + 1) == u'\n')
                        continue;
                    // The next line is the leading of its first run lower
                    const auto &next = c + 1 < t.size() || i + 1 >= runs.size() ? runs.at(i) : runs.at(i + 1);
                    baselineOffset += leadingOf(next);
                    ++breaks;
                    if (!glyphSeen) {
                        partOffset = baselineOffset;
                        breaksBefore = breaks;
                    }
                } else if (!t.at(c).isSpace()) {
                    glyphSeen = true;
                }
            }
        }
        if (glyphSeen) {
            Element part;
            QList<int> baselines;
            if (!outputTextRuns(textIndex, partRuns, &part, &baselines))
                return false;
            if (!part.type.isEmpty()) {
                auto &attrs = part.attributes;
                // The layer's opacity is the container's
                attrs.remove("style_opa"_L1);
                // Where the paragraphs start, left of the indent
                qreal paragraphX = attrs.value("x"_L1).toInt();
                if (list.centered) {
                    // The lines are centered on the text origin and moved
                    // right by the indent; the label is as wide on both sides
                    const qreal textX = list.markers.isEmpty() ? indents.at(start) : list.markers.first().textX;
                    const int x = qRound(text->textOrigin().x() + textX) - attrs.value("width"_L1).toInt() / 2;
                    attrs.insert("x", QString::number(x));
                    paragraphX = x - textX;
                } else {
                    attrs.insert("x", QString::number(qRound(paragraphX) + indents.at(start)));
                    // A paragraph box keeps its right edge
                    bool fixedWidth = false;
                    const int width = attrs.value("width"_L1).toInt(&fixedWidth);
                    if (fixedWidth && paragraph)
                        attrs.insert("width", QString::number(qMax(1, width - indents.at(start))));
                }
                attrs.insert("y", QString::number(attrs.value("y"_L1).toInt() + qRound(partOffset)));
                for (const auto &m : list.markers) {
                    if (!m.drawn || m.run < start || m.run >= end || baselines.isEmpty())
                        continue;
                    const bool placed = paragraph || list.centered;
                    const int line = placed ? 0 : breaksAt.at(m.run - start) - breaksBefore;
                    Element marker = outputListMarker(textIndex, runs.at(m.run), paragraphX + m.x, m.column,
                                                      baselines.at(qBound(0, line, int(baselines.size()) - 1))
                                                          + qRound(partOffset));
                    if (placed) {
                        // The item's first character, counted in the label's text
                        QString before;
                        for (qsizetype i = start; i < m.run; ++i)
                            before += runs.at(i).fontCaps == 2 ? runs.at(i).text.toUpper() : runs.at(i).text;
                        qsizetype blank = 0;
                        while (blank < before.size() && before.at(blank).isSpace())
                            ++blank;
                        marker.attributes.insert("place_marker", QString::number(before.mid(blank).toUcs4().size()));
                        usesPlaceMarker = true;
                    }
                    markers.append(marker);
                }
                addSlantRoom(text, partRuns, &part);
                parts.append(part);
            }
        }
        start = end;
    }

    // The container covers the parts, which it clips: one as wide as its text
    // has room for twice the text's box, as a centered label (outputTextRuns).
    // The slant of the first and last glyphs gets its room, and so does what
    // LVGL draws beside and below a label's own box (a quarter of its font's
    // line height) in a paragraph's.
    const SlantRoom room = slantRoom(runs);
    const int overhang = paragraph ? runFont(runs.first()).metrics.lineHeight / 4 : 0;
    int left = rect.x() - room.left;
    int right = rect.x() + rect.width() * 2;
    int top = rect.y();
    int bottom = rect.y() + rect.height();
    for (const Element &part : std::as_const(parts)) {
        const int x = part.attributes.value("x"_L1).toInt();
        const int y = part.attributes.value("y"_L1).toInt();
        bool fixedWidth = false;
        int width = part.attributes.value("width"_L1).toInt(&fixedWidth);
        if (!fixedWidth)
            width = rect.width() * 2;
        // The markers of centered lines stand left of them
        left = qMin(left, list.centered ? x - indents.first() - 1 : x);
        right = qMax(right, x + width + room.right);
        top = qMin(top, y);
        bottom = qMax(bottom, y + part.attributes.value("height"_L1).toInt());
    }
    element->type = "lv_obj";
    const QRect box(left, top, right + overhang - left, bottom + overhang - top);
    if (!outputBase(textIndex, element, box))
        return false;
    outputPlainBox(box, element);
    element->attributes.insert("clickable", "false"); // as an lv_label
    // The text first: <base>_place_marker takes the first child for it
    for (Element &part : parts + markers) {
        part.attributes.insert("x", QString::number(part.attributes.value("x"_L1).toInt() - left));
        part.attributes.insert("y", QString::number(part.attributes.value("y"_L1).toInt() - top));
        element->children.append(part);
    }
    return true;
}

bool QPsdExporterLvglPlugin::runsNeedSpans(const QPsdTextLayerItem *text, const QList<QPsdTextLayerItem::Run> &runs) const
{
    // The file TinyTTF draws a run from; empty for the built-in font, which
    // also draws a color font's run when its emoji are not (emojiDrawn)
    const auto ttfPath = [this](const QPsdTextLayerItem::Run &run) {
        const TtfFace face = ttfFace(run.font);
        return face.isValid() ? face.path : QString();
    };
    // Runs drawn from different font files (runFont) need a span each, too,
    // as do drawn color emoji (emojiFont), for which only the group makes room
    return lvglRunsNeedSpans(runs, ttfFace(runs.first().font).isValid())
        || std::any_of(runs.cbegin(), runs.cend(), [&](const QPsdTextLayerItem::Run &run) {
               return emojiDrawn(text, run) || ttfPath(run) != ttfPath(runs.first());
           });
}

qreal QPsdExporterLvglPlugin::glyphPaint(const QPsdTextLayerItem *text, QColor *color) const
{
    // With effects, the fill opacity applies to the glyphs only, not to
    // style_opa (displayOpacity)
    const qreal fill = computeEffectiveOpacity(text).hasEffects ? qBound(0.0, text->fillOpacity(), 1.0) : 1.0;
    // A Normal color overlay paints the glyph shapes with its color at its
    // opacity, over the glyphs at the fill opacity: for one text color that
    // is one color and one opacity
    const auto overlay = lvglNormalColorOverlay(text);
    if (!overlay)
        return fill;
    drawn.colorOverlay = true;
    const QColor c(overlay->nativeColor());
    const qreal o = qBound(0.0, overlay->opacity(), 1.0);
    const qreal alpha = o + fill * (1.0 - o);
    if (alpha > 0) {
        const auto mix = [&](int t, int v) {
            return qBound(0, qRound((v * o + t * fill * (1.0 - o)) / alpha), 255);
        };
        *color = QColor(mix(color->red(), c.red()), mix(color->green(), c.green()), mix(color->blue(), c.blue()));
    }
    return alpha;
}

bool QPsdExporterLvglPlugin::outputTextRuns(const QModelIndex &textIndex, const QList<QPsdTextLayerItem::Run> &runs,
                                            Element *element, QList<int> *baselines) const
{
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    if (runs.isEmpty())
        return true;

    if (runsNeedSpans(text, runs)) {
        element->type = "lv_spangroup";
        const QRect rect = computeTextBounds(text);
        if (!outputBase(textIndex, element, rect))
            return false;
        outputTextSpans(textIndex, runs, rect, element, baselines);
        return true;
    }

    element->type = "lv_label";
    QRect rect = computeTextBounds(text);
    if (!outputBase(textIndex, element, rect))
        return false;

    // The runs' text with the line breaks between them (a run ends with
    // its paragraph's), without the white space around the whole
    QString fullText;
    for (const auto &run : runs) {
        fullText += run.fontCaps == 2 ? run.text.toUpper() : run.text;
    }
    fullText = fullText.trimmed();
    element->attributes.insert("text", fullText);

    const auto &firstRun = runs.first();
    QColor color = firstRun.color;
    const qreal textAlpha = glyphPaint(text, &color);
    element->attributes.insert("style_text_color", u"0x%1"_s.arg(color.rgb() & 0xFFFFFF, 6, 16, QChar('0')));
    if (textAlpha < 1.0)
        element->attributes.insert("style_text_opa", QString::number(qRound(textAlpha * 255)));

    if (firstRun.underline || firstRun.strikethrough) {
        QStringList decor;
        if (firstRun.underline)
            decor << u"LV_TEXT_DECOR_UNDERLINE"_s;
        if (firstRun.strikethrough)
            decor << u"LV_TEXT_DECOR_STRIKETHROUGH"_s;
        element->attributes.insert("style_text_decor", decor.join(" | "_L1));
    }

    const RunFont labelFont = runFont(firstRun);
    element->attributes.insert("style_text_font",
                               shiftedFont(labelFont.value, 0, firstRun.fauxItalic,
                                           glyphTable(text, firstRun, labelFont, color, flatBackdrop(textIndex))));

    // Letter space in px, as Photoshop's tracking (and All Caps' capital
    // spacing, lvglCapsSpacing)
    {
        const qreal ls = lvglLetterSpace(firstRun.font) + lvglCapsSpacing(firstRun, ttfFace(firstRun.font).isValid());
        if (qAbs(ls) > 0.01 || firstRun.fauxBold)
            element->attributes.insert("style_text_letter_space", QString::number(qRound(ls) + lvglFauxBoldSpace(firstRun)));
    }

    // Explicit leading, or Photoshop's auto leading (autoLeading × size),
    // maps to the space added to Montserrat's line height, so that the
    // baselines of lines that follow (broken or, in paragraph text, wrapped)
    // are the leading apart; the first line stays where it is
    int lineSpace = 0;
    const qreal leading = firstRun.lineHeight > 0 ? firstRun.lineHeight
                          : firstRun.autoLeading * firstRun.font.pointSizeF();
    if (leading > 0 && (fullText.contains(u'\n') || text->textType() == QPsdTextLayerItem::TextType::ParagraphText)) {
        lineSpace = qRound(leading) - labelFont.metrics.lineHeight;
        if (lineSpace != 0)
            element->attributes.insert("style_text_line_space", QString::number(lineSpace));
    }

    const QString align = horizontalAlignmentString(firstRun.alignment, {"left"_L1, "right"_L1, "center"_L1, {}});
    element->attributes.insert("style_text_align", align);

    // Only paragraph text wraps in Photoshop. The box above is measured with
    // the PSD font, and the wider Montserrat would wrap point text inside it,
    // so point text keeps its lines and gets room to grow on the side its
    // alignment leaves free.
    if (text->textType() != QPsdTextLayerItem::TextType::ParagraphText) {
        // A label clips at its box in this mode. The slant of faux italic
        // reaches out of it on the sides where the box ends with the text:
        // such a label wraps instead, which draws beyond the sides, and is
        // wide enough for its lines.
        const bool slanted = align != "center"_L1 && slantRoom(runs).right > 0;
        element->attributes.insert("long_mode", slanted ? "LV_LABEL_LONG_MODE_WRAP"_L1 : "LV_LABEL_LONG_MODE_CLIP"_L1);
        if (align == "center"_L1) {
            element->attributes.insert("x", QString::number(rect.x() - rect.width() / 2));
            element->attributes.insert("width", QString::number(rect.width() * 2));
        } else if (align == "right"_L1) {
            const int width = slanted ? qMax(rect.width() * 2, lvglUnbrokenWidth(runs, ttfFace(firstRun.font).isValid()))
                                      : rect.width() * 2;
            element->attributes.insert("x", QString::number(rect.x() + rect.width() - width));
            element->attributes.insert("width", QString::number(width));
        } else {
            element->attributes.insert("width", "LV_SIZE_CONTENT"_L1);
        }

        // The label's top is not the PSD font's ascent: the first line's
        // baseline sits on the point text origin, as in Photoshop, using the
        // metrics of the Montserrat size actually drawn.
        const auto metrics = labelFont.metrics;
        const int lineCount = fullText.count(u'\n') + 1;
        const int baselineFromTop = metrics.lineHeight - metrics.baseLine;
        element->attributes.insert("y", QString::number(qRound(text->textOrigin().y()) - baselineFromTop));
        element->attributes.insert("height", QString::number(lineCount * (metrics.lineHeight + lineSpace) - lineSpace));
    }

    if (baselines) {
        const int first = element->attributes.value("y"_L1).toInt() + labelFont.metrics.lineHeight - labelFont.metrics.baseLine;
        for (qsizetype line = 0; line <= fullText.count(u'\n'); ++line)
            baselines->append(first + int(line) * (labelFont.metrics.lineHeight + lineSpace));
    }

    // Baseline shift of the runs (one for all, lvglRunsNeedSpans): the
    // label is that much higher (a positive shift is up, as in Photoshop).
    // A transform turns about the unshifted baseline (applyTextTransform),
    // so the shift turns with the text.
    const auto shiftedRun = std::find_if(runs.cbegin(), runs.cend(), [](const QPsdTextLayerItem::Run &run) {
        return !run.text.trimmed().isEmpty();
    });
    const int shift = shiftedRun != runs.cend() ? lvglBaselineShift(*shiftedRun) : 0;
    if (shift != 0 && text->orientation() != Qt::Vertical)
        element->attributes.insert("y", QString::number(element->attributes.value("y"_L1).toInt() - shift));

    return true;
}

// The group carries what is one per text (alignment, line space, opacity,
// position and wrapping as outputText does for a label); every span carries
// its run's color, Montserrat size, letter space and decoration. A span
// keeps the line breaks of its run: the group does not break between spans.
void QPsdExporterLvglPlugin::outputTextSpans(const QModelIndex &textIndex, const QList<QPsdTextLayerItem::Run> &runs,
                                             const QRect &rect, Element *element, QList<int> *baselines) const
{
    const auto *text = static_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    usesSpans = true;

    // The runs' text, without the white space before the first glyph and
    // after the last one (as the label trims it)
    QStringList pieces;
    for (const auto &run : runs)
        pieces.append(run.fontCaps == 2 ? run.text.toUpper() : run.text);
    for (qsizetype i = 0; i < pieces.size(); ++i) {
        QString &p = pieces[i];
        qsizetype n = 0;
        while (n < p.size() && p.at(n).isSpace())
            ++n;
        p.remove(0, n);
        if (!p.isEmpty())
            break;
    }
    for (qsizetype i = pieces.size() - 1; i >= 0; --i) {
        QString &p = pieces[i];
        qsizetype n = p.size();
        while (n > 0 && p.at(n - 1).isSpace())
            --n;
        p.truncate(n);
        if (!p.isEmpty())
            break;
    }

    qsizetype firstIndex = 0;
    while (firstIndex < pieces.size() - 1 && pieces.at(firstIndex).isEmpty())
        ++firstIndex;
    const auto &firstRun = runs.at(firstIndex);
    const RunFont groupFont = runFont(firstRun);

    QColor firstColor = firstRun.color;
    const qreal textAlpha = glyphPaint(text, &firstColor); // the same for every run

    element->attributes.insert("style_text_font", groupFont.value);
    if (textAlpha < 1.0)
        element->attributes.insert("style_text_opa", QString::number(qRound(textAlpha * 255)));

    // Lines as LVGL lays them out: each line is as high as the tallest font
    // of the spans on it, and its baseline is that font's
    // (ownFont: drawn by TinyTTF)
    struct Line { int lineHeight = 0; int baselineFromTop = 0; bool ownFont = false; };
    QList<Line> lines(1);
    // The spans: a run's piece, or for Small Caps (lvglSmallCapsDrawn) its
    // lower-case letters as capitals at lvglSmallCapsRatio of the size and
    // the other characters at the full size, as Photoshop synthesizes them
    struct SpanPiece { QString text; QPsdTextLayerItem::Run run; };
    QList<SpanPiece> spanPieces;
    for (qsizetype i = 0; i < runs.size(); ++i) {
        const QString &piece = pieces.at(i);
        if (piece.isEmpty())
            continue;
        const auto &run = runs.at(i);
        if (!lvglSmallCapsDrawn(run)) {
            spanPieces.append({ piece, run });
            continue;
        }
        QPsdTextLayerItem::Run small = run;
        small.font.setPointSizeF(run.font.pointSizeF() * lvglSmallCapsRatio);
        qsizetype start = 0;
        while (start < piece.size()) {
            const bool lower = piece.at(start).isLower();
            qsizetype end = start + 1;
            while (end < piece.size() && piece.at(end).isLower() == lower)
                ++end;
            const QString segment = piece.mid(start, end - start);
            spanPieces.append({ lower ? segment.toUpper() : segment, lower ? small : run });
            start = end;
        }
    }
    const std::optional<QColor> backdrop = flatBackdrop(textIndex);
    // Baseline shift: the span's glyphs drawn higher by a shifted font
    // (shiftedFont); the group gets room for them above and below its lines
    int shiftUp = 0;
    int shiftDown = 0;
    const bool shiftDrawn = text->orientation() != Qt::Vertical;
    // The spans of color emoji get their font when the lines are known
    struct EmojiSpan { qsizetype child; qsizetype line; qsizetype lineCount; QPsdTextLayerItem::Run run; int shift; };
    QList<EmojiSpan> emojiSpans;
    for (const SpanPiece &spanPiece : std::as_const(spanPieces)) {
        const QString &piece = spanPiece.text;
        const auto &run = spanPiece.run;
        const RunFont spanFont = runFont(run);
        const auto metrics = spanFont.metrics;
        const QStringList segments = piece.split(u'\n');
        const bool emoji = emojiDrawn(text, run);
        if (emoji)
            emojiSpans.append({ element->children.size(), lines.size() - 1, segments.size(), run,
                                shiftDrawn ? lvglBaselineShift(run) : 0 });
        for (qsizetype s = 0; s < segments.size(); ++s) {
            if (s > 0)
                lines.append(Line {});
            // A line break counts for its line, as LVGL measures it with
            // the text before it
            if (segments.at(s).isEmpty() && s == segments.size() - 1)
                continue;
            Line &line = lines.last();
            if (metrics.lineHeight > line.lineHeight)
                line = { metrics.lineHeight, metrics.lineHeight - metrics.baseLine,
                         spanFont.value.startsWith("ttf "_L1) };
        }

        Element span;
        span.type = "lv_span";
        span.attributes.insert("text", piece);
        QColor color = run.color;
        glyphPaint(text, &color);
        span.attributes.insert("style_text_color", u"0x%1"_s.arg(color.rgb() & 0xFFFFFF, 6, 16, QChar('0')));
        // A translucent run color: the span's own text opacity replaces
        // the group's
        if (run.color.alpha() < 255)
            span.attributes.insert("style_text_opa", QString::number(qRound(textAlpha * run.color.alpha())));
        const int shift = shiftDrawn ? lvglBaselineShift(run) : 0;
        if (!emoji)
            span.attributes.insert("style_text_font", shiftedFont(spanFont.value, shift, run.fauxItalic,
                                                                  glyphTable(text, run, spanFont, color, backdrop)));
        shiftUp = qMax(shiftUp, shift);
        shiftDown = qMax(shiftDown, -shift);
        if (const int ls = lvglRunLetterSpace(run, ttfFace(run.font).isValid()); ls != 0)
            span.attributes.insert("style_text_letter_space", QString::number(ls));
        if (run.underline || run.strikethrough) {
            QStringList decor;
            if (run.underline)
                decor << u"LV_TEXT_DECOR_UNDERLINE"_s;
            if (run.strikethrough)
                decor << u"LV_TEXT_DECOR_STRIKETHROUGH"_s;
            span.attributes.insert("style_text_decor", decor.join(" | "_L1));
        }
        element->children.append(span);
    }
    const auto groupMetrics = groupFont.metrics;
    for (Line &line : lines) {
        if (line.lineHeight == 0)
            line = { groupMetrics.lineHeight, groupMetrics.lineHeight - groupMetrics.baseLine };
    }
    for (const EmojiSpan &emoji : std::as_const(emojiSpans)) {
        // The base line of a font file's line is the one TinyTTF's glyphs
        // stand on, one pixel above LVGL's (TtfFace::metrics)
        const int up = lines.at(emoji.line).ownFont ? 1 : 0;
        // LVGL clips the group to its lines. Where they do not hold the
        // emoji, the emoji's font is given a line that does and that, as
        // the highest, is the line's; else it has the built-in font's.
        const FontMetrics extent = emojiExtent(emoji.run);
        const int emojiAbove = extent.lineHeight - extent.baseLine + emoji.shift + up;
        const int emojiBelow = extent.baseLine - emoji.shift - up;
        int above = 0;
        int below = 0;
        bool fits = true;
        for (qsizetype i = emoji.line; i < emoji.line + emoji.lineCount && i < lines.size(); ++i) {
            const int lineAbove = lines.at(i).baselineFromTop + up;
            const int lineBelow = lines.at(i).lineHeight - lineAbove;
            fits = fits && emojiAbove <= lineAbove && emojiBelow <= lineBelow;
            above = qMax(above, lineAbove);
            below = qMax(below, lineBelow);
        }
        FontMetrics metrics = runFont(emoji.run).metrics;
        if (!fits) {
            above = qMax(above, emojiAbove);
            below = qMax(below, emojiBelow);
            metrics = { above + below, below };
            for (qsizetype i = emoji.line; i < emoji.line + emoji.lineCount && i < lines.size(); ++i)
                lines[i] = { above + below, above - up, up > 0 };
        }
        element->children[emoji.child].attributes.insert("style_text_font",
            shiftedFont(emojiFont(emoji.run, up, metrics), emoji.shift, false, -1));
    }

    // Explicit leading, or Photoshop's auto leading (autoLeading × size),
    // maps to the space added to Montserrat's line height
    int lineSpace = 0;
    const qreal leading = firstRun.lineHeight > 0 ? firstRun.lineHeight
                          : firstRun.autoLeading * firstRun.font.pointSizeF();
    if (leading > 0 && (lines.size() > 1 || text->textType() == QPsdTextLayerItem::TextType::ParagraphText)) {
        lineSpace = qRound(leading) - (emojiSpans.isEmpty() ? groupMetrics.lineHeight : lines.first().lineHeight);
        if (lineSpace != 0)
            element->attributes.insert("style_text_line_space", QString::number(lineSpace));
    }

    const QString align = horizontalAlignmentString(firstRun.alignment, {"left"_L1, "right"_L1, "center"_L1, {}});
    element->attributes.insert("style_text_align", align);

    // Paragraph text wraps in its box (fixed size: the group breaks lines at
    // the width and clips). Point text keeps its lines, positioned as a
    // label's (see outputText): the first baseline on the text origin.
    if (text->textType() != QPsdTextLayerItem::TextType::ParagraphText) {
        if (align == "center"_L1) {
            element->attributes.insert("x", QString::number(rect.x() - rect.width() / 2));
            element->attributes.insert("width", QString::number(rect.width() * 2));
        } else if (align == "right"_L1) {
            element->attributes.insert("x", QString::number(rect.x() - rect.width()));
            element->attributes.insert("width", QString::number(rect.width() * 2));
        } else if (slantRoom(runs).right > 0) {
            // The group clips at its width: room for the slant of the last
            // glyph after the widest line
            element->attributes.insert("width", QString::number(
                qMax(rect.width() * 2, lvglUnbrokenWidth(runs, true) + slantRoom(runs).right)));
        } else {
            element->attributes.insert("width", "LV_SIZE_CONTENT"_L1);
        }
        int height = 0;
        for (const Line &line : std::as_const(lines))
            height += line.lineHeight + lineSpace;
        element->attributes.insert("y", QString::number(qRound(text->textOrigin().y()) - lines.first().baselineFromTop));
        element->attributes.insert("height", QString::number(height - lineSpace));
    }

    if (baselines) {
        int y = element->attributes.value("y"_L1).toInt();
        for (const Line &line : std::as_const(lines)) {
            baselines->append(y + line.baselineFromTop);
            y += line.lineHeight + lineSpace;
        }
    }

    // The group draws its spans inside its box: shifted glyphs get as much
    // room above and below as they are shifted, the lines stay in place
    if (shiftUp > 0 || shiftDown > 0) {
        auto &attrs = element->attributes;
        attrs.insert("y", QString::number(attrs.value("y"_L1).toInt() - shiftUp));
        bool fixedHeight = false;
        const int height = attrs.value("height"_L1).toInt(&fixedHeight);
        if (fixedHeight)
            attrs.insert("height", QString::number(height + shiftUp + shiftDown));
        if (shiftUp > 0)
            attrs.insert("style_pad_top", QString::number(shiftUp));
        if (shiftDown > 0)
            attrs.insert("style_pad_bottom", QString::number(shiftDown));
    }
}

QPsdExporterLvglPlugin::SlantRoom QPsdExporterLvglPlugin::slantRoom(const QList<QPsdTextLayerItem::Run> &runs) const
{
    constexpr qreal slant = 0.17633; // as the generated <base>_slant()
    SlantRoom room;
    for (const auto &run : runs) {
        if (!run.fauxItalic || run.text.trimmed().isEmpty())
            continue;
        const RunFont font = runFont(run);
        if (!font.value.startsWith("ttf "_L1))
            continue;
        // One more pixel for the row's part of a pixel
        room.left = qMax(room.left, qCeil(slant * font.metrics.baseLine) + 1);
        room.right = qMax(room.right, qCeil(slant * (font.metrics.lineHeight - font.metrics.baseLine)) + 1);
    }
    return room;
}

void QPsdExporterLvglPlugin::outputPlainBox(const QRect &rect, Element *element) const
{
    element->type = "lv_obj";
    outputRect(rect, element);
    element->attributes.insert("style_bg_opa", "0");
    element->attributes.insert("style_border_width", "0");
    element->attributes.insert("style_pad_all", "0");
    element->attributes.insert("style_radius", "0");
    element->attributes.insert("scrollbar_mode", "off");
    element->attributes.insert("scrollable", "false");
}

// An lv_spangroup clips its glyphs at the width it breaks its lines at, so it
// cannot be given room for the slant without moving the text or its line
// breaks. What the slant draws beside the group is shown by strips: a box as
// wide as the slant reaches, next to the group's edge, that clips a copy of the
// group. The copy lies inside the strip's side of the group with its glyphs
// moved back by as much (movedFont), so that both draw the same text and each
// pixel is drawn once. Only on the sides where the text can end at the group's
// edge: both in paragraph text, the aligned one in point text (outputTextSpans).
void QPsdExporterLvglPlugin::addSlantRoom(const QPsdTextLayerItem *text, const QList<QPsdTextLayerItem::Run> &runs,
                                          Element *element) const
{
    if (element->type != "lv_spangroup"_L1)
        return;
    SlantRoom room = slantRoom(runs);
    if (text->textType() != QPsdTextLayerItem::TextType::ParagraphText) {
        const QString align = element->attributes.value("style_text_align"_L1);
        if (align == "center"_L1 || align == "right"_L1)
            room.left = 0;
        if (align != "right"_L1)
            room.right = 0;
    }
    if (room.left == 0 && room.right == 0)
        return;

    const auto value = [&](QLatin1StringView key) { return element->attributes.value(key).toInt(); };
    const QRect group(value("x"_L1), value("y"_L1), value("width"_L1), value("height"_L1));
    Element container;
    container.id = element->id;
    element->id.clear();
    outputPlainBox(group.adjusted(-room.left, 0, room.right, 0), &container);
    container.attributes.insert("clickable", "false");
    // The opacity and the transform are the whole text's
    for (const QString &key : element->attributes.keys()) {
        if (key.startsWith("style_opa"_L1) || key.startsWith("style_transform_"_L1))
            container.attributes.insert(key, element->attributes.take(key));
    }
    if (container.attributes.contains("style_transform_pivot_x"_L1)) {
        container.attributes.insert("style_transform_pivot_x",
            QString::number(container.attributes.value("style_transform_pivot_x"_L1).toInt() + room.left));
    }
    element->attributes.insert("x", QString::number(room.left));
    element->attributes.insert("y", "0");
    container.children.append(*element);

    // move: px from the group to its copy
    const auto addStrip = [&](int x, int width, int move) {
        Element strip;
        outputPlainBox(QRect(x, 0, width, group.height()), &strip);
        strip.attributes.insert("clickable", "false");
        strip.note = u"the slant beside the span group"_s;
        Element copy = *element;
        copy.attributes.insert("x", QString::number(room.left + move - x));
        for (Element &span : copy.children) {
            span.attributes.insert("style_text_font", movedFont(span.attributes.value("style_text_font"_L1), -move));
            // The lines are not slanted, the group shows them whole
            span.attributes.remove("style_text_decor"_L1);
        }
        strip.children.append(copy);
        container.children.append(strip);
    };
    if (room.left > 0)
        addStrip(0, room.left, -room.left);
    if (room.right > 0)
        addStrip(room.left + group.width(), room.right, room.right);
    *element = container;
}

// A shape layer is always a native lv_obj: a rectangle, a rounded rectangle
// or, for what LVGL cannot draw, a placeholder at the layer's bounds. What
// LVGL cannot draw of it is left out and reported, never drawn into an image
// (owner, 2026-12-23):
// - a stroke painted with a diamond gradient (LVGL borders are one solid
//   color; a linear or radial gradient stroke is vector-drawn and a pattern
//   stroke is the pattern's tile under a mask, see below, and both are
//   reported where they cannot be)
// - a diamond gradient fill (a texture brush), a hatch fill or a pattern fill
// - a layer mask other than a rectangle, a rounded one or a circle
//   (outputNativeMasks clips to these; an lv_obj has no raster mask)
// A non-square ellipse and any other custom vector path are drawn with LVGL's
// vector drawing (outputVectorPath): an lv_canvas at the layer's bounds whose
// generated code draws the path, which needs LV_USE_VECTOR_GRAPHIC. Only an
// ellipse filled with an angle gradient, which lv_draw_vector lacks, stays
// an lv_obj (its radius draws a stadium) with its geometry reported.
bool QPsdExporterLvglPlugin::outputShape(const QModelIndex &shapeIndex, Element *element) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    const auto path = shape->pathInfo();

    bool hasPen = shape->pen().style() != Qt::NoPen;
    // A linear or radial gradient stroke is drawn by outputVectorPath
    // (lv_draw_vector stroke gradient); it is reported below where the
    // shape is not vector-drawn
    bool gradientStroke = false;
    // A pattern stroke is drawn over the finished shape (wrapPatternStroke);
    // the shape itself has no pen then
    std::optional<PatternStroke> patternStroke;
    if (hasPen) {
        const QBrush penBrush = shape->pen().brush();
        QString omitted;
        if (penBrush.gradient() && shape->strokePatternId().isEmpty()
            && (penBrush.gradient()->type() == QGradient::LinearGradient
                || penBrush.gradient()->type() == QGradient::RadialGradient))
            gradientStroke = true;
        else if (penBrush.gradient())
            omitted = u"gradient stroke"_s;
        else if (penBrush.style() == Qt::TexturePattern)
            omitted = u"diamond gradient stroke"_s;
        else if (!shape->strokePatternId().isEmpty())
            patternStroke.emplace();
        else if (penBrush.style() != Qt::SolidPattern)
            omitted = u"stroke"_s;
        if (patternStroke) {
            hasPen = false;
            if (shape->pen().style() != Qt::SolidLine)
                reportUnsupported(shape, u"stroke dash"_s);
        } else if (!omitted.isEmpty()) {
            reportUnsupported(shape, omitted);
            hasPen = false;
        }
    }
    // LVGL borders are solid lines
    if (hasPen && shape->pen().style() != Qt::SolidLine)
        reportUnsupported(shape, u"stroke dash"_s);

    // The fill; QPsdAbstractLayerItem::gradient() is the gradient overlay
    const QGradient *gradient = shape->brush().gradient();
    // The sampled gradient fill: the diamond (a texture brush) and the
    // reflected gradient are drawn from it (outputDiamondQuadrants,
    // reflectedGradientDef)
    const QPsdShapeLayerItem::FillGradient fill = shape->fillGradient();
    const bool diamondFill = !gradient && shape->brush().style() == Qt::TexturePattern
            && fill.type == "Dmnd" && fill.extent > 0 && !fill.lut.isEmpty()
            && [&] {
                   // The L1 distance keeps its quadrants axis-aligned only
                   // at right angles
                   const qreal r = std::fmod(std::abs(fill.angle), 90.0);
                   return r < 0.01 || r > 89.99;
               }();
    const bool reflectedFill = gradient && gradient->type() == QGradient::LinearGradient
            && fill.type == "Rflc" && fill.extent > 0 && !fill.lut.isEmpty();
    const bool stripesFill = gradient && gradient->type() == QGradient::LinearGradient
            && fill.type == "Lnr " && fill.stripes && fill.extent > 0 && !fill.lut.isEmpty()
            && [&] {
                   const qreal r = std::fmod(std::abs(fill.angle), 90.0);
                   return r < 0.01 || r > 89.99;
               }();
    bool hasFill = gradient || diamondFill || shape->brush().style() == Qt::SolidPattern;
    if (!gradient && !diamondFill) {
        const Qt::BrushStyle bs = shape->brush().style();
        if (bs == Qt::TexturePattern)
            reportUnsupported(shape, u"diamond gradient fill"_s);
        else if (bs != Qt::NoBrush && bs != Qt::SolidPattern)
            reportUnsupported(shape, u"fill"_s);
    }
    // A pattern fill is drawn from its tile, by a box (not by a custom path)
    const bool patternFill = !gradient && shape->brush().style() == Qt::NoBrush && !shape->vscgPatternId().isEmpty()
            && !model()->guiLayerTreeItemModel()->patternImage(shape->vscgPatternId()).isNull()
            && path.type != QPsdAbstractLayerItem::PathInfo::Path;
    if (!gradient && !diamondFill && !patternFill && shape->brush().style() == Qt::NoBrush
        && !shape->vscgPatternId().isEmpty())
        reportUnsupported(shape, u"pattern fill"_s);

    // A layer mask is clipped to or reported after the shape is drawn
    // (outputNativeMasks, reportOmissions)

    // A non-square ellipse is a custom path of the ellipse in path.rect
    // (QPsdAbstractLayerItem::vectorMask); lv_obj draws it as a stadium, the
    // nearest shape it has
    const bool isEllipse = [&] {
        if (path.type != QPsdAbstractLayerItem::PathInfo::Path || path.rect.isEmpty())
            return false;
        QPainterPath ellipse;
        ellipse.addEllipse(path.rect);
        return ellipse == path.path;
    }();

    // A gradient stroke needs the vector path: a box keeps its fill drawn by
    // the lv_obj (angle, diamond, stripes, reflected, pattern) and its
    // effects (shadow, inner effects, stroke effect) only without it
    if (gradientStroke) {
        const bool isPath = path.type == QPsdAbstractLayerItem::PathInfo::Path;
        const bool isBox = path.type == QPsdAbstractLayerItem::PathInfo::Rectangle
                           || path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle;
        const bool angleFill = gradient && gradient->type() == QGradient::ConicalGradient;
        const bool vectorDrawn = !path.path.isEmpty() && !shape->rect().isEmpty()
                && ((isPath && !(isEllipse && (angleFill || diamondFill || stripesFill)))
                    || (isBox && !angleFill && !diamondFill && !stripesFill && !reflectedFill && !patternFill
                               && lvglLayerEffects(shape).isEmpty()));
        if (!vectorDrawn) {
            reportUnsupported(shape, u"gradient stroke"_s);
            hasPen = false;
            gradientStroke = false;
        }
    }

    // Photoshop strokes the path itself. A fill the lv_obj draws from the
    // layer's rect (angle, diamond, stripes, reflected, pattern) and layer
    // effects, which follow the stroked shape, keep the stroke reported, as
    // for a gradient stroke, and so do a stroke blend mode, a moved pattern
    // (phase), a missing tile and a scaled export
    if (patternStroke) {
        const auto vstk = shape->record().additionalLayerInformation().value("vstk").value<QPsdVectorStrokeData>();
        const bool angleFill = gradient && gradient->type() == QGradient::ConicalGradient;
        if (path.type == QPsdAbstractLayerItem::PathInfo::None || path.path.isEmpty() || shape->rect().isEmpty()
            || angleFill || diamondFill || stripesFill || reflectedFill || patternFill
            || !lvglLayerEffects(shape).isEmpty() || !lvglIsPlainBlend(vstk.strokeStyleBlendMode())
            || !shape->strokePatternPhase().isNull()
            || model()->guiLayerTreeItemModel()->patternImage(shape->strokePatternId()).isNull()
            || imageScaling || !qFuzzyCompare(horizontalScale, 1.0) || !qFuzzyCompare(verticalScale, 1.0)) {
            reportUnsupported(shape, u"pattern stroke"_s);
            patternStroke.reset();
        } else {
            patternStroke->path = path.path.translated(shape->rect().topLeft());
            patternStroke->width = computeStrokeWidth(shape->pen(), unitScale);
            patternStroke->position = shape->strokeAlignment() == QPsdShapeLayerItem::StrokeInside ? QPsdBorder::Inner
                    : shape->strokeAlignment() == QPsdShapeLayerItem::StrokeOutside ? QPsdBorder::Outer
                                                                                    : QPsdBorder::Center;
            patternStroke->pen = shape->pen();
            // Laid out from the document's origin; the alpha of the pen is
            // the opacity of the stroke
            patternStroke->tile = { shape->strokePatternId(), shape->strokePatternScale(),
                                    shape->strokePatternAngle(), QPointF(0, 0), shape->pen().color().alphaF() };
        }
    }
    const auto outputPatternStroke = [&] {
        if (patternStroke && !wrapPatternStroke(*patternStroke, {}, element))
            reportUnsupported(shape, u"pattern stroke"_s);
    };

    const QGradient *overlay = gradientOverlay(shape, gradient, hasFill, hasPen);

    bool fillChildren = false; // the fill is drawn by children of the element
    // box: el's rect on the canvas
    auto outputGradientOrSolid = [&](Element *el, const QRect &box) {
        // More stripes than LVGL's stops hold
        const StripeRuns stripes = stripesFill ? stripeRuns(shape, fill, box) : StripeRuns();
        const bool stripeBands = 2 * stripes.size() > lvglMaxGradientStops && stripes.size() <= 256;
        if (overlay) {
            el->attributes.insert("style_bg_opa", "255");
            QString gradName = generateGradientName(shape->name());
            exportedGradients.append(makeGradientDef(gradName, overlay));
            el->attributes.insert("style_bg_grad", gradName);
        } else if (reflectedFill) {
            el->attributes.insert("style_bg_opa", "255");
            QString gradName = generateGradientName(shape->name());
            exportedGradients.append(reflectedGradientDef(gradName, fill));
            el->attributes.insert("style_bg_grad", gradName);
        } else if (stripeBands) {
            el->attributes.insert("style_bg_opa", "0");
            const int inset = hasPen ? qRound(computeStrokeWidth(shape->pen(), unitScale)) : 0;
            outputStripeBands(stripes, box, inset, el);
            fillChildren = true;
        } else if (gradient) {
            el->attributes.insert("style_bg_opa", "255");
            QString gradName = generateGradientName(shape->name());
            exportedGradients.append(makeGradientDef(gradName, gradient));
            el->attributes.insert("style_bg_grad", gradName);
        } else if (diamondFill) {
            el->attributes.insert("style_bg_opa", "0");
            const int inset = hasPen ? qRound(computeStrokeWidth(shape->pen(), unitScale)) : 0;
            outputDiamondQuadrants(shape, fill, box, inset, el);
            fillChildren = true;
        } else if (patternFill) {
            el->attributes.insert("style_bg_opa", "0");
            const int inset = hasPen ? qRound(computeStrokeWidth(shape->pen(), unitScale)) : 0;
            if (outputPatternFill(shape, box, inset, el))
                fillChildren = true;
            else
                reportUnsupported(shape, u"pattern fill"_s);
        } else if (hasFill) {
            QColor color = shape->brush().color();
            el->attributes.insert("style_bg_color", u"0x%1"_s.arg(color.rgb() & 0xFFFFFF, 6, 16, QChar('0')));
            el->attributes.insert("style_bg_opa", QString::number(color.alpha()));
        } else {
            el->attributes.insert("style_bg_opa", "0");
        }
        // Remove default LVGL theme border unless the shape has a pen
        if (hasPen) {
            const qreal bw = computeStrokeWidth(shape->pen(), unitScale);
            el->attributes.insert("style_border_width", QString::number(qRound(bw)));
            el->attributes.insert("style_border_color",
                u"0x%1"_s.arg(shape->pen().color().rgb() & 0xFFFFFF, 6, 16, QChar('0')));
            el->attributes.insert("style_border_opa", QString::number(shape->pen().color().alpha()));
        } else {
            el->attributes.insert("style_border_width", "0");
        }
    };

    // LVGL's box shadow is cast by the object's whole box: it stands for
    // Photoshop's shadow of the shape only when the box is the shape's
    // opaque alpha (an opaque fill, no layer mask)
    const auto boxShadow = [&] {
        if (!shape->layerMask().isNull() || !hasFill)
            return;
        if (gradient) {
            for (const auto &stop : gradient->stops()) {
                if (stop.second.alpha() < 255)
                    return;
            }
        } else if (diamondFill) {
            for (QRgb c : fill.lut) {
                if (qAlpha(c) < 255)
                    return;
            }
        } else if (shape->brush().color().alpha() < 255) {
            return;
        }
        outputBoxShadow(shape, element);
    };
    // The pattern overlay covers the shape's fill: the box of a
    // square-cornered shape with an opaque fill, no stroke of its own and no
    // mask (outputPatternOverlay looks at the stroke effect). A gradient
    // overlay drawn as the shape's bg_grad is opaque and hides it
    // in Photoshop; the child would cover the gradient, so it stays reported
    const auto patternOverlay = [&] {
        if (!shape->layerMask().isNull() || !hasFill || hasPen || overlay)
            return;
        if (gradient) {
            for (const auto &stop : gradient->stops()) {
                if (stop.second.alpha() < 255)
                    return;
            }
        } else if (diamondFill) {
            for (QRgb c : fill.lut) {
                if (qAlpha(c) < 255)
                    return;
            }
        } else if (shape->brush().color().alpha() < 255) {
            return;
        }
        outputPatternOverlay(shape, element);
    };
    // The inner shadow and inner glow follow the shape's alpha: the box of a
    // square-cornered shape with an opaque fill, no stroke and no mask
    const auto innerEffects = [&] {
        if (!shape->layerMask().isNull() || !hasFill || hasPen)
            return;
        if (gradient) {
            for (const auto &stop : gradient->stops()) {
                if (stop.second.alpha() < 255)
                    return;
            }
        } else if (shape->brush().color().alpha() < 255) {
            return;
        }
        outputInnerEffects(shape, element);
    };

    // lv_draw_vector fills with a color, a linear or a radial gradient. An
    // ellipse whose gradient overlay is drawn stays the lv_obj that has it
    // as its bg_grad, and so does one with an angle, a diamond or a stripes
    // fill, which the lv_obj draws (quadrants, bands)
    const bool angleGradient = gradient && gradient->type() == QGradient::ConicalGradient;
    const bool vectorPath = (path.type == QPsdAbstractLayerItem::PathInfo::Path || gradientStroke
                             || (patternStroke && gradient))
                            && !path.path.isEmpty() && !shape->rect().isEmpty()
                            && !(isEllipse && (angleGradient || overlay || diamondFill || stripesFill));

    if (vectorPath) {
        if (angleGradient)
            reportUnsupported(shape, u"angle gradient fill"_s);
        // The quadrants of a diamond fill are boxes, not the path
        if (diamondFill)
            reportUnsupported(shape, u"diamond gradient fill"_s);
        // The path is drawn with its fill, without the overlay
        if (overlay)
            reportUnsupported(shape, lvglEffectName(LvglEffect::GradientOverlay));
        if (!outputBase(shapeIndex, element))
            return false;
        const bool drawFill = hasFill && !angleGradient && !diamondFill;
        if (!drawFill && !hasPen) {
            // Neither fill nor stroke to draw: an empty object keeps the
            // layer's place, its id and its opacity
            element->type = "lv_obj";
            element->attributes.insert("style_bg_opa", "0");
            element->attributes.insert("style_border_width", "0");
            outputPatternStroke();
            return true;
        }
        element->type = "lv_canvas";
        // Without LV_USE_VECTOR_GRAPHIC: the stadium of an ellipse, else
        // an empty object
        Element fallback;
        if (isEllipse) {
            outputGradientOrSolid(&fallback, shape->rect());
            fallback.attributes.insert("style_radius",
                                       QString::number(qRound(qMin(path.rect.width(), path.rect.height()) / 2)));
        } else {
            fallback.attributes.insert("style_bg_opa", "0");
            fallback.attributes.insert("style_border_width", "0");
        }
        element->fallback = fallback.attributes;
        outputVectorPath(shape, angleGradient ? nullptr : gradient, drawFill, hasPen, isEllipse, element);
    } else if (path.type == QPsdAbstractLayerItem::PathInfo::None) {
        element->type = "lv_obj";
        if (!outputBase(shapeIndex, element))
            return false;
        outputGradientOrSolid(element, shape->rect());
        outputFlatShapeOverlay(shape, element);
        patternOverlay();
        boxShadow();
        innerEffects();
        outputStrokeEffect(shape, element);
    } else if (path.type == QPsdAbstractLayerItem::PathInfo::Rectangle
               || path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle || isEllipse) {
        if (isEllipse)
            reportUnsupported(shape, u"ellipse geometry"_s);
        element->type = "lv_obj";
        QRect outer;
        if (hasPen) {
            const qreal dw = computeStrokeWidth(shape->pen(), unitScale);
            // path.rect is relative to the layer rect
            outer = adjustRectForStroke(path.rect, shape->strokeAlignment(), dw)
                        .translated(shape->rect().topLeft()).toAlignedRect();
        } else if (patternStroke) {
            // The layer's rect has the stroke in it
            outer = path.rect.translated(shape->rect().topLeft()).toAlignedRect();
        }
        if (!outputBase(shapeIndex, element, outer))
            return false;

        outputGradientOrSolid(element, outer.isEmpty() ? shape->rect() : outer);
        outputFlatShapeOverlay(shape, element);

        const qreal radius = isEllipse ? qMin(path.rect.width(), path.rect.height()) / 2 : path.radius;
        if (radius > 0) {
            element->attributes.insert("style_radius", QString::number(qRound(radius)));
            // The diamond's quadrants and the stripe bands follow the
            // rounded corners
            if (fillChildren)
                element->attributes.insert("style_clip_corner", "true");
        }
        if (!isEllipse && qRound(radius) == 0)
            patternOverlay();
        // The stadium of a non-circular ellipse is not its shape: its
        // shadow stays reported
        if (!isEllipse || qAbs(path.rect.width() - path.rect.height()) < 0.5)
            boxShadow();
        if (!isEllipse && qRound(radius) == 0)
            innerEffects();
        // The stadium of a non-circular ellipse is not its outline either
        if (!isEllipse || qAbs(path.rect.width() - path.rect.height()) < 0.5)
            outputStrokeEffect(shape, element);
    } else {
        // A path without elements or without bounds: an empty object keeps
        // the layer's place, its id and its opacity
        reportUnsupported(shape, u"path geometry"_s);
        if (overlay)
            reportUnsupported(shape, lvglEffectName(LvglEffect::GradientOverlay));
        element->type = "lv_obj";
        if (!outputBase(shapeIndex, element))
            return false;
        element->attributes.insert("style_bg_opa", "0");
        element->attributes.insert("style_border_width", "0");
    }
    outputPatternStroke();
    return true;
}

// Photoshop paints a gradient overlay over every pixel of the layer: the
// fill and the stroke. LVGL draws it natively as the object's bg_grad in
// place of the fill (makeGradientDef: linear, radial, angle and reflected;
// the geometry of QPsdAbstractLayerItem::gradient(), as for gradient fills)
// when that is Photoshop's result: one enabled overlay in Normal mode at 100%
// opacity, aligned with the layer, with opaque stops, over an opaque fill and
// without a stroke under it (an LVGL border is one solid color). Otherwise
// the fill is drawn without the overlay and the overlay is reported: a
// diamond overlay as "diamond gradient overlay effect" (no LVGL gradient
// has its shape), any other as "gradient overlay effect". Calibrated against
// the Photoshop composites of psd-zoo effect/gradient_overlay_*.psd.
const QGradient *QPsdExporterLvglPlugin::gradientOverlay(const QPsdShapeLayerItem *shape, const QGradient *fillGradient,
                                                         bool hasFill, bool hasPen) const
{
    const auto overlays = lvglGradientOverlays(shape);
    if (overlays.isEmpty() && !shape->hasGradientOverlay())
        return nullptr;
    // reportOmissions leaves the overlay to this function
    drawn.gradientOverlay = true;
    const QGradient *overlay = shape->gradient();
    const auto data = overlays.value(0);
    const bool opaqueFill = [&] {
        if (!hasFill)
            return false;
        if (!fillGradient && shape->brush().style() == Qt::TexturePattern) {
            // A diamond fill drawn from its sampled ramp
            const auto lut = shape->fillGradient().lut;
            return !lut.isEmpty() && std::all_of(lut.cbegin(), lut.cend(), [](QRgb c) { return qAlpha(c) == 255; });
        }
        if (!fillGradient)
            return shape->brush().color().alpha() == 255;
        for (const auto &stop : fillGradient->stops()) {
            if (stop.second.alpha() < 255)
                return false;
        }
        return true;
    }();
    const bool opaqueStops = [&] {
        if (!overlay)
            return false;
        for (const auto &stop : overlay->stops()) {
            if (stop.second.alpha() < 255)
                return false;
        }
        return true;
    }();
    const QByteArray mode = data.value("Md  ").value<QPsdEnum>().value();
    const QByteArray type = data.value("Type").value<QPsdEnum>().value();
    if (overlays.size() == 1 && type == "Dmnd") {
        reportUnsupported(shape, u"diamond gradient overlay effect"_s);
        return nullptr;
    }
    if (overlays.size() == 1 && overlay && opaqueStops && opaqueFill && !hasPen
        && (mode.isEmpty() || QPsdBlend::from(mode) == QPsdBlend::Normal)
        && lvglDescriptorNumber(data, "Opct", 100) >= 99.5
        && data.value("Algn", true).toBool()) {
        return overlay;
    }
    reportUnsupported(shape, lvglEffectName(LvglEffect::GradientOverlay));
    return nullptr;
}

namespace {

// A coordinate as a C float literal
QString lvglFloat(qreal v)
{
    QString s = QString::number(v, 'f', 3);
    while (s.endsWith(u'0'))
        s.chop(1);
    if (s.endsWith(u'.'))
        s.append(u'0');
    if (s == "-0.0"_L1)
        s = u"0.0"_s;
    return s + u'f';
}

// The lv_vector_path_* calls that build `path` (relative to the canvas) in
// the lv_vector_path_t `path` of the generated code, from the points array
// `pts`. A subpath that ends where it starts is closed.
void lvglAppendVectorPath(QStringList *lines, const QString &pts, const QPainterPath &path)
{
    QStringList points;
    QStringList calls;
    const auto point = [&](const QPointF &p) {
        points.append(u"{ %1, %2 }"_s.arg(lvglFloat(p.x()), lvglFloat(p.y())));
        return u"&%1[%2]"_s.arg(pts).arg(points.size() - 1);
    };
    const auto same = [](const QPointF &a, const QPointF &b) {
        return qAbs(a.x() - b.x()) < 0.0005 && qAbs(a.y() - b.y()) < 0.0005;
    };
    QPointF start;
    QPointF last;
    int segments = 0;       // of the current subpath
    bool lastIsLine = false; // its last segment is a line
    const auto endSubpath = [&] {
        if (segments > 1 && same(start, last)) {
            // The line back to the start is what closing draws
            if (lastIsLine) {
                calls.removeLast();
                points.removeLast();
            }
            calls.append(u"lv_vector_path_close(path);"_s);
        }
        segments = 0;
    };
    for (int i = 0; i < path.elementCount(); ++i) {
        const QPainterPath::Element e = path.elementAt(i);
        switch (e.type) {
        case QPainterPath::MoveToElement:
            endSubpath();
            start = last = e;
            calls.append(u"lv_vector_path_move_to(path, %1);"_s.arg(point(e)));
            break;
        case QPainterPath::LineToElement:
            last = e;
            ++segments;
            lastIsLine = true;
            calls.append(u"lv_vector_path_line_to(path, %1);"_s.arg(point(e)));
            break;
        case QPainterPath::CurveToElement: {
            if (i + 2 >= path.elementCount())
                break;
            const QPointF c2 = path.elementAt(i + 1);
            const QPointF end = path.elementAt(i + 2);
            i += 2;
            // A corner knot of Photoshop: both handles lie on their knots
            if (same(e, last) && same(c2, end)) {
                last = end;
                ++segments;
                lastIsLine = true;
                calls.append(u"lv_vector_path_line_to(path, %1);"_s.arg(point(end)));
                break;
            }
            last = end;
            ++segments;
            lastIsLine = false;
            const QString a = point(e);
            const QString b = point(c2);
            calls.append(u"lv_vector_path_cubic_to(path, %1, %2, %3);"_s.arg(a, b, point(end)));
            break; }
        default:
            break;
        }
    }
    endSubpath();

    lines->append(u"static const lv_fpoint_t %1[] = {"_s.arg(pts));
    for (qsizetype i = 0; i < points.size(); i += 4)
        lines->append(u"    "_s + points.mid(i, 4).join(u", "_s) + u","_s);
    lines->append(u"};"_s);
    lines->append(calls);
}

} // namespace

// The path of a shape layer, drawn at run time by LVGL's vector drawing
// (lv_draw_vector, LV_USE_VECTOR_GRAPHIC) into an lv_canvas of the layer's
// bounds: draw commands in the generated C, no image file. The path keeps
// its subpaths, its curves and its fill rule; it is filled with the shape's
// color or its linear or radial gradient and stroked with the solid pen or
// its linear or radial gradient.
// lv_draw_vector strokes on the path's center line: an ellipse or a box is
// stroked along its outline moved by half the width, as its inside or
// outside alignment asks; for another path the alignment is left out and
// reported.
void QPsdExporterLvglPlugin::outputVectorPath(const QPsdShapeLayerItem *shape, const QGradient *gradient,
                                              bool hasFill, bool hasPen, bool isEllipse, Element *element) const
{
    usesVector = true;
    const auto info = shape->pathInfo();
    const QSize size = shape->rect().size();
    QStringList &out = element->vector;
    const auto hex = [](const QColor &c) {
        return u"lv_color_hex(0x%1)"_s.arg(c.rgb() & 0xFFFFFF, 6, 16, QChar('0'));
    };

    out << u"lv_draw_buf_t * buf = lv_draw_buf_create(%1, %2, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);"_s
               .arg(size.width()).arg(size.height());
    out << u"if (buf != NULL) {"_s;
    QStringList body;
    body << u"lv_canvas_set_draw_buf($obj, buf);"_s;
    body << u"lv_obj_add_event_cb($obj, qpsd_canvas_delete_cb, LV_EVENT_DELETE, buf);"_s;
    body << u"lv_canvas_fill_bg($obj, lv_color_black(), LV_OPA_TRANSP);"_s;
    body << u"lv_layer_t layer;"_s;
    body << u"lv_canvas_init_layer($obj, &layer);"_s;
    body << u"lv_draw_vector_dsc_t * dsc = lv_draw_vector_dsc_create(&layer);"_s;
    body << u"lv_vector_path_t * path = lv_vector_path_create(LV_VECTOR_PATH_QUALITY_HIGH);"_s;
    lvglAppendVectorPath(&body, u"pts"_s, info.path);

    // A linear or radial gradient for the fill or the stroke ("fill",
    // "stroke"), appended to to; its stops are the static array named
    // stopsName
    const auto setGradient = [&](QStringList *to, const QGradient *g, const QString &target,
                                 const QString &stopsName) {
        const QList<GradientStop> stops = [&] {
            QList<GradientStop> list;
            for (const auto &stop : g->stops())
                list.append({ qRound(stop.first * 255), stop.second.rgb() & 0xFFFFFF, stop.second.alpha() });
            // lv_vector_gradient_t holds LV_GRADIENT_MAX_STOPS stops
            return lvglCapGradientStops(list);
        }();
        QString line = u"static const lv_grad_stop_t %1[] = {"_s.arg(stopsName);
        for (const auto &stop : stops) {
            line += u" { LV_COLOR_MAKE(0x%1, 0x%2, 0x%3), %4, %5 },"_s
                        .arg((stop.rgb >> 16) & 0xFF, 2, 16, QChar('0'))
                        .arg((stop.rgb >> 8) & 0xFF, 2, 16, QChar('0'))
                        .arg(stop.rgb & 0xFF, 2, 16, QChar('0'))
                        .arg(stop.opa).arg(stop.offset);
        }
        *to << line + u" };"_s;
        if (g->type() == QGradient::RadialGradient) {
            const auto *rg = static_cast<const QRadialGradient *>(g);
            *to << u"lv_draw_vector_dsc_set_%1_radial_gradient(dsc, %2, %3, %4);"_s
                        .arg(target, lvglFloat(rg->center().x()), lvglFloat(rg->center().y()), lvglFloat(rg->radius()));
        } else {
            const auto *lg = static_cast<const QLinearGradient *>(g);
            *to << u"lv_draw_vector_dsc_set_%1_linear_gradient(dsc, %2, %3, %4, %5);"_s
                        .arg(target, lvglFloat(lg->start().x()), lvglFloat(lg->start().y()),
                             lvglFloat(lg->finalStop().x()), lvglFloat(lg->finalStop().y()));
        }
        *to << u"lv_draw_vector_dsc_set_%1_gradient_color_stops(dsc, %2, %3);"_s
                    .arg(target, stopsName).arg(stops.size());
        if (g->spread() != QGradient::PadSpread) {
            *to << u"lv_draw_vector_dsc_set_%1_gradient_spread(dsc, %2);"_s
                        .arg(target, g->spread() == QGradient::ReflectSpread ? "LV_VECTOR_GRADIENT_SPREAD_REFLECT"_L1
                                                                             : "LV_VECTOR_GRADIENT_SPREAD_REPEAT"_L1);
        }
    };

    // Fill
    if (hasFill && gradient) {
        setGradient(&body, gradient, u"fill"_s, u"stops"_s);
    } else if (hasFill) {
        const QColor color = shape->brush().color();
        body << u"lv_draw_vector_dsc_set_fill_color(dsc, %1);"_s.arg(hex(color));
        body << u"lv_draw_vector_dsc_set_fill_opa(dsc, %1);"_s.arg(color.alpha());
    } else {
        body << u"lv_draw_vector_dsc_set_fill_opa(dsc, LV_OPA_TRANSP);"_s;
    }
    if (info.path.fillRule() == Qt::OddEvenFill)
        body << u"lv_draw_vector_dsc_set_fill_rule(dsc, LV_VECTOR_FILL_EVENODD);"_s;

    // Stroke
    QStringList stroke;
    QPainterPath strokePath;
    if (hasPen) {
        const QPen pen = shape->pen();
        const qreal width = computeStrokeWidth(pen, unitScale);
        const auto alignment = shape->strokeAlignment();
        if (alignment != QPsdShapeLayerItem::StrokeCenter) {
            const qreal d = alignment == QPsdShapeLayerItem::StrokeInside ? width / 2 : -width / 2;
            const QRectF r = info.rect.adjusted(d, d, -d, -d);
            const bool box = info.type == QPsdAbstractLayerItem::PathInfo::Rectangle
                             || info.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle;
            if (isEllipse) {
                if (r.width() > 0 && r.height() > 0)
                    strokePath.addEllipse(r);
            } else if (box) {
                // A box (a gradient stroke, outputShape) is stroked along
                // the box moved by half the width; its corner radius moves
                // with it, a square corner stays square
                const qreal radius = info.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle && info.radius > 0
                                             ? qMax<qreal>(0, info.radius - d) : 0;
                if (r.width() > 0 && r.height() > 0) {
                    if (radius > 0)
                        strokePath.addRoundedRect(r, radius, radius);
                    else
                        strokePath.addRect(r);
                }
            } else {
                reportUnsupported(shape, alignment == QPsdShapeLayerItem::StrokeInside
                                             ? u"stroke alignment Inside"_s : u"stroke alignment Outside"_s);
            }
        }
        // A linear or radial gradient stroke (outputShape leaves out the
        // others); its stops carry the stroke's opacity
        const QGradient *penGradient = pen.brush().gradient();
        if (penGradient && (penGradient->type() == QGradient::LinearGradient
                            || penGradient->type() == QGradient::RadialGradient)) {
            setGradient(&stroke, penGradient, u"stroke"_s, u"stroke_stops"_s);
        } else {
            stroke << u"lv_draw_vector_dsc_set_stroke_color(dsc, %1);"_s.arg(hex(pen.color()));
            stroke << u"lv_draw_vector_dsc_set_stroke_opa(dsc, %1);"_s.arg(pen.color().alpha());
        }
        stroke << u"lv_draw_vector_dsc_set_stroke_width(dsc, %1);"_s.arg(lvglFloat(width));
        if (pen.capStyle() == Qt::RoundCap)
            stroke << u"lv_draw_vector_dsc_set_stroke_cap(dsc, LV_VECTOR_STROKE_CAP_ROUND);"_s;
        else if (pen.capStyle() == Qt::SquareCap)
            stroke << u"lv_draw_vector_dsc_set_stroke_cap(dsc, LV_VECTOR_STROKE_CAP_SQUARE);"_s;
        if (pen.joinStyle() == Qt::RoundJoin) {
            stroke << u"lv_draw_vector_dsc_set_stroke_join(dsc, LV_VECTOR_STROKE_JOIN_ROUND);"_s;
        } else if (pen.joinStyle() == Qt::BevelJoin) {
            stroke << u"lv_draw_vector_dsc_set_stroke_join(dsc, LV_VECTOR_STROKE_JOIN_BEVEL);"_s;
        } else {
            stroke << u"lv_draw_vector_dsc_set_stroke_miter_limit(dsc, %1);"_s
                          .arg(qBound(1, qRound(pen.miterLimit()), 65535));
        }
    }
    if (strokePath.isEmpty()) {
        // Fill and stroke of the one path
        body << stroke;
        body << u"lv_draw_vector_dsc_add_path(dsc, path);"_s;
    } else {
        // The fill, then the stroke along its own ellipse
        if (hasFill)
            body << u"lv_draw_vector_dsc_add_path(dsc, path);"_s;
        body << u"lv_vector_path_clear(path);"_s;
        lvglAppendVectorPath(&body, u"stroke_pts"_s, strokePath);
        body << u"lv_draw_vector_dsc_set_fill_opa(dsc, LV_OPA_TRANSP);"_s;
        body << stroke;
        body << u"lv_draw_vector_dsc_add_path(dsc, path);"_s;
    }
    body << u"lv_draw_vector(dsc);"_s;
    body << u"lv_vector_path_delete(path);"_s;
    body << u"lv_draw_vector_dsc_delete(dsc);"_s;
    body << u"lv_canvas_finish_layer($obj, &layer);"_s;
    // The vector draw leaves premultiplied pixels: the canvas is blended
    // as such, else its alpha is lost
    body << u"buf->header.cf = LV_COLOR_FORMAT_ARGB8888_PREMULTIPLIED;"_s;
    for (const QString &line : std::as_const(body))
        out << u"    "_s + line;
    out << u"}"_s;
}

// The shape layer's raster as an lv_image. Nothing calls it: a shape is
// never drawn as an image to imitate Photoshop (owner, 2026-12-23). It is
// kept only as the output of a shape a person marks for image export with an
// export hint, which this exporter does not handle yet.
bool QPsdExporterLvglPlugin::outputShapeImage(const QPsdShapeLayerItem *shape, const QModelIndex &index, Element *element) const
{
    if (shape->image().isNull())
        return true;
    imageStore = QPsdImageStore(dir, "images"_L1);
    const QString name = saveLayerImage(static_cast<const QPsdAbstractLayerItem *>(shape));
    if (name.isEmpty())
        return true;
    drawn.layerImage = true;
    const QFileInfo fi(name);
    const QString imageName = fi.completeBaseName();
    exportedImages.append(qMakePair(imageName, name));
    element->type = "lv_image";
    if (!outputBase(index, element))
        return false;
    element->attributes.insert("src", imageName);
    recolorImage(shape, element);
    return true;
}

// Whether LVGL's Normal blending gives Photoshop's shadow or glow: Normal, or
// Multiply in black, which is the same
static bool lvglShadowIsNormal(const LvglShadow &s)
{
    if (s.gradientGlow)
        return false;
    if (s.blendMode == QPsdBlend::Normal || s.blendMode == QPsdBlend::Invalid)
        return true;
    return !s.glow && s.blendMode == QPsdBlend::Multiply && (s.color.rgb() & 0xFFFFFF) == 0;
}

// Whether an outer glow in Screen mode drawn with LV_BLEND_MODE_ADDITIVE stays
// within 2 levels of it on backdrop (the canvas rect seen), the pixels in
// covered aside. At glow alpha a, Screen gives b + a * s * (255 - b) / 255 and
// the clamped sum b + a * min(s, 255 - b): equal where the backdrop or the
// glow is black or saturated. False for a null backdrop.
static bool lvglAdditiveIsScreen(const LvglShadow &glow, const QImage &backdrop, const QRect &seen,
                                 const QRect &covered)
{
    if (backdrop.isNull())
        return false;
    const int source[] = { glow.color.red(), glow.color.green(), glow.color.blue() };
    for (int y = 0; y < backdrop.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(backdrop.constScanLine(y));
        for (int x = 0; x < backdrop.width(); ++x) {
            if (covered.contains(seen.x() + x, seen.y() + y))
                continue;
            const int below[] = { qRed(line[x]), qGreen(line[x]), qBlue(line[x]) };
            for (int c = 0; c < 3; ++c) {
                const qreal screen = source[c] * (255 - below[c]) / 255.0;
                if (glow.opacity * (qMin(source[c], 255 - below[c]) - screen) > 2)
                    return false;
            }
        }
    }
    return true;
}

// The offset of a drop shadow in whole px, away from the light
static QPoint lvglShadowOffset(const LvglShadow &s, qreal unitScale)
{
    if (s.glow)
        return {};
    const qreal a = qDegreesToRadians(s.angle);
    return { qRound(-std::cos(a) * s.distance * unitScale), qRound(std::sin(a) * s.distance * unitScale) };
}

// s as the box shadow of an object (style_shadow_*)
static void lvglSetBoxShadow(const LvglShadow &s, qreal unitScale, QMap<QString, QString> *attrs)
{
    const QPoint offset = lvglShadowOffset(s, unitScale);
    const int spread = qRound(s.size * s.spread * unitScale);
    // LVGL blurs over the whole width, half of it outside the edge
    const int width = qMax(1, qRound(lvglShadowBlurScale * s.size * (1 - s.spread) * unitScale));
    attrs->insert("style_shadow_width", QString::number(width));
    if (spread != 0)
        attrs->insert("style_shadow_spread", QString::number(spread));
    if (offset.x() != 0)
        attrs->insert("style_shadow_offset_x", QString::number(offset.x()));
    if (offset.y() != 0)
        attrs->insert("style_shadow_offset_y", QString::number(offset.y()));
    attrs->insert("style_shadow_color", u"0x%1"_s.arg(s.color.rgb() & 0xFFFFFF, 6, 16, QChar('0')));
    attrs->insert("style_shadow_opa", QString::number(qRound(s.opacity * 255)));
}

// LVGL draws one box shadow per object, cast by its box (with its radius):
// the shadow rectangle is the box grown by style_shadow_spread and moved by
// the offset, blurred over style_shadow_width centered on its edge.
// Photoshop's shadow is the layer's alpha grown by size * spread and blurred
// by the rest of the size. The first enabled drop shadow is drawn, else the
// outer glow; what LVGL's box shadow cannot draw stays reported: further
// drop shadows, the glow next to a drawn drop shadow (where splitBoxShadows
// does not give each its own object), blend modes other than Normal (Multiply
// in black is the same; splitBoxShadows draws some Screen glows), gradient
// glows, and (drawn without them) noise and a non-linear contour.
void QPsdExporterLvglPlugin::outputBoxShadow(const QPsdAbstractLayerItem *item, Element *element) const
{
    drawn.shadowBox = true;
    const qreal globalAngle = model()->guiLayerTreeItemModel()->globalLightAngle();
    const auto drops = lvglShadows(item, false, globalAngle);
    std::optional<LvglShadow> shadow;
    if (!drops.isEmpty()) {
        const LvglShadow &first = drops.first();
        if (first.knockout && !item->transparencyShapesLayer()) {
            // With Transparency Shapes Layer off the layer knocks its drop
            // shadow out everywhere: Photoshop draws none
            drawn.dropShadow = true;
        } else if (lvglShadowIsNormal(first)) {
            shadow = first;
            drawn.dropShadow = true;
        }
        if (drawn.dropShadow && drops.size() > 1)
            reportUnsupported(item, lvglEffectName(LvglEffect::DropShadow));
    }
    if (!shadow) {
        const auto glows = lvglShadows(item, true, globalAngle);
        if (!glows.isEmpty() && lvglShadowIsNormal(glows.first())) {
            shadow = glows.first();
            drawn.outerGlow = true;
        }
    }
    if (!shadow)
        return;

    const LvglShadow &s = *shadow;
    const QString name = s.glow ? u"outer glow"_s : u"drop shadow"_s;
    if (s.noise > 0)
        reportUnsupported(item, u"%1 effect noise"_s.arg(name));
    if (!s.linearContour)
        reportUnsupported(item, u"%1 effect contour"_s.arg(name));

    lvglSetBoxShadow(s, unitScale, &element->attributes);
}

// Shadows LVGL cannot put on the layer's own object are drawn as objects of
// their own, behind it: element becomes a plain container that holds them and
// then the layer. The container takes the layer's id, and its opacity as
// style_opa_layered, so that both apply to the layer with its shadows as in
// Photoshop. Not for an interactive layer, whose touch area (traverseTree) is
// exactly its box and clips what is outside, and not for a layer blend mode
// other than Normal, which LVGL would apply to the shadows too.
void QPsdExporterLvglPlugin::outputShadowObjects(const QModelIndex &index, Element *element) const
{
    const auto *item = model()->layerItem(index);
    const auto hint = model()->layerHint(index);
    if (element->type.isEmpty() || (hint.interactive && !toSnakeCase(hint.id).isEmpty())
        || !lvglIsPlainBlend(item->record().blendMode()))
        return;

    QList<Element> behind;
    if (item->type() == QPsdAbstractLayerItem::Text) {
        if (!textShadowObjects(static_cast<const QPsdTextLayerItem *>(item), *element, &behind))
            return;
    } else if (!splitBoxShadows(index, element, &behind)) {
        return;
    }

    // An object's box with the shadow around it. A label as wide as its text
    // has room for twice the text's box, as a centered one (outputTextRuns).
    const auto reach = [&](const Element &e) {
        const auto value = [&](QLatin1StringView key) { return e.attributes.value(key).toInt(); };
        bool fixedWidth = false;
        int width = e.attributes.value("width"_L1).toInt(&fixedWidth);
        if (!fixedWidth)
            width = 2 * computeTextBounds(static_cast<const QPsdTextLayerItem *>(item)).width();
        QRect box(value("x"_L1), value("y"_L1), width, value("height"_L1));
        // A stroke drawn as an outline lies around the box
        const int outline = qMax(0, value("style_outline_width"_L1) + value("style_outline_pad"_L1));
        box.adjust(-outline, -outline, outline, outline);
        // The slant of a label's glyphs reaches out of its box
        if (e.type == "lv_label"_L1) {
            const SlantRoom room = slantRoom(static_cast<const QPsdTextLayerItem *>(item)->runs());
            box.adjust(-room.left, 0, room.right, 0);
        }
        if (!e.attributes.contains("style_shadow_width"_L1))
            return box;
        const int grow = value("style_shadow_width"_L1) / 2 + value("style_shadow_spread"_L1) + 1;
        return box.united(box.adjusted(-grow, -grow, grow, grow)
                              .translated(value("style_shadow_offset_x"_L1), value("style_shadow_offset_y"_L1)));
    };
    QRect bounds = reach(*element);
    for (const Element &e : std::as_const(behind))
        bounds = bounds.united(reach(e));

    Element container;
    container.type = "lv_obj";
    container.id = element->id;
    element->id.clear();
    outputRect(bounds, &container);
    container.attributes.insert("style_bg_opa", "0");
    container.attributes.insert("style_border_width", "0");
    container.attributes.insert("style_pad_all", "0");
    container.attributes.insert("style_radius", "0");
    container.attributes.insert("scrollbar_mode", "off");
    container.attributes.insert("scrollable", "false");
    // A label takes no clicks; neither does what is added around a layer
    container.attributes.insert("clickable", "false");
    for (const char *key : { "style_opa", "style_opa_layered" }) {
        if (element->attributes.contains(QLatin1StringView(key)))
            container.attributes.insert("style_opa_layered", element->attributes.take(QLatin1StringView(key)));
    }
    behind.append(*element);
    for (Element &e : behind) {
        e.attributes.insert("x", QString::number(e.attributes.value("x"_L1).toInt() - bounds.x()));
        e.attributes.insert("y", QString::number(e.attributes.value("y"_L1).toInt() - bounds.y()));
        container.children.append(e);
    }
    *element = container;
}

// Distance of the 3x3 copies that stand in for the blur of a text shadow, per
// pixel of its size. Measured on the Photoshop composites of psd-zoo
// text/with_effect (size 5), psb/text_and_effects (4) and
// text/list_bullet_with_effect (3): 0.3 to 0.4 scores 99.92, 98.84 to 99.03
// and 97.57, one copy 94.51, 96.04 and 95.06, no shadow 79.52, 88.63 and
// 87.97. 5x5 copies at the same distances are at most 0.4 better, for 25
// labels.
static constexpr qreal lvglTextShadowPitch = 0.35;

// The first enabled drop shadow of a text: copies of its label, span group or
// list container in the shadow's color, moved by the angle and distance.
// Without a size (blur) that is one copy, Photoshop's shadow. LVGL cannot blur
// glyphs: a size is drawn as a grid of 3x3 copies whose opacities add up to
// the shadow's, and stays reported (reportOmissions), as do the text's
// further drop shadows. Only for a text drawn where Photoshop puts it (no
// warp, path, transform or vertical text), without masks, and with opaque
// glyphs, under which Photoshop's knocked out shadow is not seen.
bool QPsdExporterLvglPlugin::textShadowObjects(const QPsdTextLayerItem *text, const Element &element,
                                               QList<Element> *behind) const
{
    const auto drops = lvglShadows(text, false, model()->guiLayerTreeItemModel()->globalLightAngle());
    if (drops.isEmpty())
        return false;
    const LvglShadow &s = drops.first();
    if (!lvglShadowIsNormal(s) || (s.knockout && !text->transparencyShapesLayer()))
        return false;
    const LvglTextTransform transform = lvglTextTransform(text);
    if (text->isWarped() || !text->textPath().isEmpty() || text->orientation() != Qt::Horizontal || transform.drawn
        || transform.rotationOmitted || transform.transformOmitted || transform.glyphScaleOmitted)
        return false;
    if (!text->layerMask().isNull() || text->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None
        || text->fillOpacity() < 1.0)
        return false;
    const auto runs = text->runs();
    if (runs.isEmpty() || std::any_of(runs.cbegin(), runs.cend(), [](const auto &run) { return run.color.alpha() < 255; }))
        return false;

    const qreal size = s.size * unitScale;
    const bool blurred = size > 0.001;
    const int n = blurred ? 1 : 0;
    const int pitch = blurred ? qMax(1, qRound(lvglTextShadowPitch * size)) : 0;
    const int copies = (2 * n + 1) * (2 * n + 1);
    // Drawn over each other, all copies give the shadow's opacity
    const int opa = qRound(255 * (1 - std::pow(1 - s.opacity, 1.0 / copies)));
    const std::function<void(Element *)> recolor = [&](Element *e) {
        if (e->attributes.contains("style_text_color"_L1))
            e->attributes.insert("style_text_color", u"0x%1"_s.arg(s.color.rgb() & 0xFFFFFF, 6, 16, QChar('0')));
        if (e->type == "lv_label"_L1 || e->type == "lv_spangroup"_L1)
            e->attributes.insert("style_text_opa", QString::number(opa));
        // A bullet (outputListMarker)
        if (e->attributes.contains("style_bg_color"_L1)) {
            e->attributes.insert("style_bg_color", u"0x%1"_s.arg(s.color.rgb() & 0xFFFFFF, 6, 16, QChar('0')));
            e->attributes.insert("style_bg_opa", QString::number(opa));
        }
        if (e->attributes.contains("style_border_color"_L1)) {
            e->attributes.insert("style_border_color", u"0x%1"_s.arg(s.color.rgb() & 0xFFFFFF, 6, 16, QChar('0')));
            e->attributes.insert("style_border_opa", QString::number(opa));
        }
        if (e->attributes.contains("style_text_font"_L1))
            e->attributes.insert("style_text_font", shadowFont(e->attributes.value("style_text_font"_L1)));
        for (Element &child : e->children)
            recolor(&child);
    };
    const QPoint offset = lvglShadowOffset(s, unitScale);
    Element shadow = element;
    shadow.id.clear();
    shadow.attributes.remove("style_opa"_L1); // the container's
    shadow.note = u"drop shadow of the text"_s;
    recolor(&shadow);
    const QPoint origin(shadow.attributes.value("x"_L1).toInt() + offset.x(),
                        shadow.attributes.value("y"_L1).toInt() + offset.y());
    for (int row = -n; row <= n; ++row) {
        for (int column = -n; column <= n; ++column) {
            shadow.attributes.insert("x", QString::number(origin.x() + column * pitch));
            shadow.attributes.insert("y", QString::number(origin.y() + row * pitch));
            behind->append(shadow);
        }
    }

    // The stroke, which a label leaves out, would cast the shadow too
    if (!blurred && !lvglLayerEffects(text).contains(LvglEffect::Stroke)) {
        drawn.dropShadow = true;
        if (s.noise > 0)
            reportUnsupported(text, u"drop shadow effect noise"_s);
        if (!s.linearContour)
            reportUnsupported(text, u"drop shadow effect contour"_s);
        if (drops.size() > 1)
            reportUnsupported(text, lvglEffectName(LvglEffect::DropShadow));
    }
    return true;
}

// The outer glow of a layer whose drop shadow outputBoxShadow drew on its
// object: LVGL has one box shadow per object, so the drop shadow and, over it
// as in Photoshop, the glow each move to an object of the layer's box that
// shows nothing else. A glow in Photoshop's default Screen mode is drawn
// where LV_BLEND_MODE_ADDITIVE is the same: in a color whose channels are 0
// or 255 (Screen leaves the backdrop b, or gives b + (255 - b) at the glow's
// alpha, and so does the clamped sum), and onto the screen itself, not into
// the layer of an isolated or translucent group or of a translucent layer,
// where the backdrop is not in what LVGL blends with.
// A Screen glow of a layer without a drop shadow is the one object behind the
// layer. Its color may be any, the backdrop it is seen on then has to keep
// Additive and Screen together (lvglAdditiveIsScreen).
bool QPsdExporterLvglPlugin::splitBoxShadows(const QModelIndex &index, Element *element, QList<Element> *behind) const
{
    const auto *item = model()->layerItem(index);
    auto &attrs = element->attributes;
    const qreal globalAngle = model()->guiLayerTreeItemModel()->globalLightAngle();
    const bool withDrop = drawn.dropShadow && attrs.contains("style_shadow_width"_L1);
    // A clipped layer and a clipping base keep their own objects (traverseChildren)
    const bool glowAlone = drawn.shadowBox && !drawn.dropShadow && lvglShadows(item, false, globalAngle).isEmpty()
        && item->record().clipping() != QPsdLayerRecord::NonBase && clippedLayers(index).isEmpty();
    if ((!withDrop && !glowAlone) || drawn.outerGlow || !item->layerMask().isNull())
        return false;
    const auto glows = lvglShadows(item, true, globalAngle);
    if (glows.isEmpty())
        return false;
    const LvglShadow &glow = glows.first();
    bool additive = false;
    if (!lvglShadowIsNormal(glow)) {
        const auto extreme = [](int channel) { return channel == 0 || channel == 255; };
        if (glow.gradientGlow || glow.blendMode != QPsdBlend::Screen
            || attrs.contains("style_opa"_L1) || attrs.contains("style_opa_layered"_L1))
            return false;
        if (withDrop && (!extreme(glow.color.red()) || !extreme(glow.color.green()) || !extreme(glow.color.blue())))
            return false;
        // The glow would show through a translucent stroke
        if (glowAlone && attrs.value("style_outline_opa"_L1, u"255"_s) != "255"_L1)
            return false;
        for (QModelIndex p = index.parent(); p.isValid(); p = p.parent()) {
            const auto *group = model()->layerItem(p);
            if (!group || lvglGroupBlendMode(group) != QPsdBlend::PassThrough || displayOpacity(group))
                return false;
        }
        if (glowAlone) {
            // Where the glow is seen: around the layer's (stroked) box, on the
            // canvas, and not under a box with square corners
            const QPsdBorder *border = item->border();
            const int stroke = border && border->isEnable() ? qCeil(border->size()) : 0;
            const QRect box = item->rect().adjusted(-stroke, -stroke, stroke, stroke);
            const int reach = qCeil(glow.size) + 1;
            const QRect seen = box.adjusted(-reach, -reach, reach, reach) & QRect(QPoint(0, 0), canvasSize());
            const QRect covered = attrs.value("style_radius"_L1, u"0"_s) == "0"_L1 ? item->rect() : QRect();
            if (!covered.contains(seen) && !lvglAdditiveIsScreen(glow, backdropComposite(index, seen), seen, covered))
                return false;
        }
        additive = true;
    }

    // The layer's box, with nothing but a shadow
    Element drop;
    drop.type = "lv_obj";
    for (const char *key : { "x", "y", "width", "height" })
        drop.attributes.insert(QLatin1StringView(key), attrs.value(QLatin1StringView(key)));
    drop.attributes.insert("style_radius", attrs.value("style_radius"_L1, u"0"_s));
    drop.attributes.insert("style_bg_opa", "0");
    drop.attributes.insert("style_border_width", "0");
    drop.attributes.insert("clickable", "false");
    Element light = drop;
    // A stroke outside the box (an outline) is part of what casts the glow
    const int outline = qMax(0, attrs.value("style_outline_width"_L1).toInt()
                                    + attrs.value("style_outline_pad"_L1).toInt());
    if (glowAlone && outline > 0) {
        const auto grow = [&](const QString &key, int by) {
            light.attributes.insert(key, QString::number(light.attributes.value(key).toInt() + by));
        };
        grow(u"x"_s, -outline);
        grow(u"y"_s, -outline);
        grow(u"width"_s, 2 * outline);
        grow(u"height"_s, 2 * outline);
        if (light.attributes.value("style_radius"_L1) != "0"_L1)
            grow(u"style_radius"_s, outline);
    }
    if (withDrop) {
        for (const char *key : { "style_shadow_width", "style_shadow_spread", "style_shadow_offset_x",
                                 "style_shadow_offset_y", "style_shadow_color", "style_shadow_opa" }) {
            if (attrs.contains(QLatin1StringView(key)))
                drop.attributes.insert(QLatin1StringView(key), attrs.take(QLatin1StringView(key)));
        }
        drop.note = u"drop shadow"_s;
        behind->append(drop);
    }
    lvglSetBoxShadow(glow, unitScale, &light.attributes);
    if (additive)
        light.attributes.insert("blend_mode", "LV_BLEND_MODE_ADDITIVE");
    light.note = u"outer glow"_s;
    behind->append(light);

    drawn.outerGlow = true;
    if (glow.noise > 0)
        reportUnsupported(item, u"outer glow effect noise"_s);
    if (!glow.linearContour)
        reportUnsupported(item, u"outer glow effect contour"_s);
    return true;
}

// How a placed (smart object) layer puts its source image on the canvas.
// SoLd 'Trnf' holds the four document corners of the source (top left, top
// right, bottom right, bottom left). lv_image draws a source rotated and
// scaled about a pivot (lv_image_set_rotation, _scale_x/_y, _pivot), which
// is any corner map A*p + t whose axes stay perpendicular without a mirror.
// A skew, a mirror or a perspective (nonAffineTransform) is not expressible.
struct LvglPlacedTransform
{
    bool placed = false;      // the layer has a placement differing from the source size
    bool drawn = false;       // rotation and scale reproduce the placement
    QPoint pos;               // lv_image position for pivot
    QPoint pivot;             // relative to the source's top left
    int rotation = 0;         // 0.1 degrees, clockwise, [0, 3600)
    int scaleX = 256;         // 256 = 1.0
    int scaleY = 256;
};

static LvglPlacedTransform lvglPlacedTransform(const QPsdImageLayerItem *image, const QSize &source)
{
    LvglPlacedTransform r;
    const auto ali = image->record().additionalLayerInformation();
    if (!ali.contains("SoLd") || source.isEmpty())
        return r;
    const auto descriptor = ali.value("SoLd").value<QPsdPlacedLayerData>().descriptor().data();
    const auto corners = [&](const QByteArray &key) {
        QList<QPointF> points;
        const QVariantList list = descriptor.value(key).toList();
        if (list.size() == 8) {
            for (int i = 0; i < 8; i += 2)
                points.append(QPointF(list.at(i).toDouble(), list.at(i + 1).toDouble()));
        }
        return points;
    };
    const QList<QPointF> quad = corners("Trnf");
    if (quad.size() != 4)
        return r;
    const QPointF tl = quad.at(0);
    const QPointF u = quad.at(1) - tl; // image x axis * width
    const QPointF v = quad.at(3) - tl; // image y axis * height
    const qreal w = source.width();
    const qreal h = source.height();
    const auto near = [](qreal a, qreal b) { return qAbs(a - b) < 0.01; };
    r.placed = !(near(u.x(), w) && near(u.y(), 0) && near(v.x(), 0) && near(v.y(), h));
    if (!r.placed)
        return r;

    const qreal lu = std::hypot(u.x(), u.y());
    const qreal lv = std::hypot(v.x(), v.y());
    if (lu < 0.01 || lv < 0.01)
        return r;
    // The fourth corner on the parallelogram (no perspective), and the
    // perspective corners equal to the affine ones
    const QPointF br = quad.at(2);
    if (std::hypot(br.x() - (tl.x() + u.x() + v.x()), br.y() - (tl.y() + u.y() + v.y())) > 0.5)
        return r;
    const QList<QPointF> nonAffine = corners("nonAffineTransform");
    for (int i = 0; i < nonAffine.size(); ++i) {
        if (std::hypot(nonAffine.at(i).x() - quad.at(i).x(), nonAffine.at(i).y() - quad.at(i).y()) > 0.5)
            return r;
    }
    // Perpendicular axes (no skew), y axis clockwise of x (no mirror)
    const qreal cosAngle = (u.x() * v.x() + u.y() * v.y()) / (lu * lv);
    const qreal cross = u.x() * v.y() - u.y() * v.x();
    if (qAbs(cosAngle) > 0.002 || cross <= 0)
        return r;

    const qreal angle = qRadiansToDegrees(std::atan2(u.y(), u.x()));
    r.rotation = qRound(angle * 10) % 3600;
    if (r.rotation < 0)
        r.rotation += 3600;
    const qreal sx = lu / w;
    const qreal sy = lv / h;
    r.scaleX = qRound(sx * 256);
    r.scaleY = qRound(sy * 256);
    if (r.scaleX < 1 || r.scaleY < 1)
        return r;
    // The pivot p goes to tl + A*p; the image's top left then sits at
    // tl + A*p - p
    r.pivot = QPoint(source.width() / 2, source.height() / 2);
    const qreal px = r.pivot.x();
    const qreal py = r.pivot.y();
    const QPointF mapped = tl + QPointF(u.x() * px / w + v.x() * py / h, u.y() * px / w + v.y() * py / h);
    r.pos = QPoint(qRound(mapped.x() - px), qRound(mapped.y() - py));
    r.drawn = true;
    return r;
}

// Photoshop's Smooth bevel lights the slope of a surface that rises from the
// layer's edge over the bevel's radius r. In the pixel row d away from a
// straight edge, at its centre, the slope is s = 1 - (d + 0.5) / r and the light
// I = (sin(altitude) + cos(altitude) * s * (n.L)) / sqrt(1 + s * s), with n the
// edge's outward normal and L the light's direction in the plane. Lighter than
// the flat layer (sin(altitude)), the row gets the highlight, darker the
// shadow, each at its opacity times the share of the possible difference.
// Each edge is one strip child with that as the stops of a linear gradient, one
// per row; lvglCapGradientStops keeps the best 8 of a larger radius.
// The strips run over the whole edge and overlap in the corners, where
// Photoshop rounds the surface instead. Calibrated against the Photoshop
// composites of psd-zoo bevel/: within 2 levels but for the corners, which
// differ by up to 51, least with the left and right strips on top.
QList<QPsdExporterLvglPlugin::Element> QPsdExporterLvglPlugin::bevelStrips(const QPsdAbstractLayerItem *item,
                                                                         const LvglBevel &bevel, int w, int h) const
{
    QList<Element> strips;
    const int r = qRound(bevel.radius * unitScale);
    if (r < 1 || w < 2 * r || h < 2 * r)
        return strips;
    const qreal flat = std::sin(qDegreesToRadians(bevel.altitude));
    const qreal level = std::cos(qDegreesToRadians(bevel.altitude));
    const qreal a = qDegreesToRadians(bevel.angle);
    struct Edge {
        QRect rect;
        qreal light;     // n.L
        bool horizontal; // the gradient runs along x
        bool far;        // the edge is at the gradient's end
    };
    const Edge edges[] = {
        { QRect(0, 0, w, r), std::sin(a), false, false },
        { QRect(0, h - r, w, r), -std::sin(a), false, true },
        { QRect(0, 0, r, h), -std::cos(a), true, false },
        { QRect(w - r, 0, r, h), std::cos(a), true, true },
    };
    for (const Edge &edge : edges) {
        GradientDef def;
        def.type = GradientDef::Linear;
        (edge.horizontal ? def.p2x : def.p2y) = r;
        bool shows = false;
        for (int row = 0; row < r; ++row) {
            const qreal s = 1 - ((edge.far ? r - 1 - row : row) + 0.5) / r;
            const qreal light = qBound(0.0, (flat + level * s * edge.light) / std::sqrt(1 + s * s), 1.0);
            const bool lit = light > flat;
            const qreal share = lit ? (light - flat) / (1 - flat) : flat > 0 ? (flat - light) / flat : 0;
            const LvglInnerEffect &paint = lit ? bevel.highlight : bevel.shadow;
            GradientStop stop;
            // Where LVGL reads its 256 entry color map for this row
            stop.offset = (row * (65536 / r)) >> 8;
            stop.rgb = paint.color.rgb();
            stop.opa = qRound(paint.opacity * share * 255);
            shows |= stop.opa > 0;
            def.stops.append(stop);
        }
        if (!shows)
            continue;
        if (r == 1)
            def.stops.append({ 255, def.stops.first().rgb, def.stops.first().opa });
        def.name = generateGradientName(item->name());
        exportedGradients.append(def);
        Element strip;
        strip.type = "lv_obj";
        outputRect(edge.rect, &strip);
        strip.attributes.insert("style_bg_opa", "255");
        strip.attributes.insert("style_bg_grad", def.name);
        strip.attributes.insert("style_border_width", "0");
        strip.attributes.insert("style_radius", "0");
        strip.attributes.insert("style_pad_all", "0");
        strips.append(strip);
    }
    return strips;
}

// Photoshop's inner shadow is the layer's alpha inverted, moved by the
// offset (dx = -cos(angle) * distance, dy = sin(angle) * distance, as for the
// drop shadow), grown by size * choke and blurred by the rest of the size,
// inside the layer. For a layer whose alpha is its box, LVGL draws it with
// four strips around the moved and shrunk box: each has the effect color as
// background and box shadow (style_shadow_width = 2 * blur), and the layer
// box clips them. The blur reaches as far into the strips, where an offset
// brings them into the layer: their objects stand back from the edge by it
// and the shadow is spread by as much (addStrips).
// The edge-source inner glow is the same strips without offset and a shadow spread of blur / 2; the center-source glow is
// one child inset by the blur, its shadow spread over the blur (and, when
// translucent, a second one for the background inside it). LVGL blends
// them as Normal: the effect is drawn when that is Photoshop's result
// (Normal, Multiply in black, Screen in white) and stays reported otherwise,
// as do a gradient glow, further inner shadows and (drawn without them) noise
// and a non-linear contour or glow range. Calibrated against the Photoshop
// composites of psd-zoo effect/inner_shadow and effect/inner_glow.
// Over a layer of one flat color (Drawn::flatColor) a center glow in another
// color or blend mode is Normal too, in the glow color already blended with
// the flat one (lvglBlendedColor). Calibrated against psd-zoo
// effect/inner_glow_center (Softer, no choke, range 100%): a Precise or
// choked one, one above a satin and one on a stroked translucent layer stay
// reported.
//
// Photoshop's inverted satin colours the pixels where the layer's alpha a,
// blurred by the size, moved by +offset and by -offset agree: with opacity *
// (1 - |a(p - offset) - a(p + offset)|). The satin is a child over the whole
// box in its color, under that as an A8 mask the generated code computes at
// run time (the <base>_satin helper, style_bitmap_mask_src); nothing is
// written as an image. Without memory for the mask the helper draws the box
// inset by the offset on every side, which is the satin but for the two
// corners both copies leave: that core shrunk by the blur, its shadow
// (style_shadow_width = 2 * size) spread back over it, and its background.
// The same colors and modes are drawn. A satin that is not inverted, or whose
// core is too small to shrink, stays reported. Calibrated against the
// Photoshop composite of psd-zoo effect/satin.
void QPsdExporterLvglPlugin::outputInnerEffects(const QPsdAbstractLayerItem *item, Element *element) const
{
    const int w = element->attributes.value("width").toInt();
    const int h = element->attributes.value("height").toInt();
    if (w <= 0 || h <= 0)
        return;
    // Photoshop blends the layer and its inner effects together with the
    // layer's blend mode; LVGL would blend only the layer with it
    if (!lvglIsPlainBlend(item->record().blendMode()))
        return;
    const qreal globalAngle = model()->guiLayerTreeItemModel()->globalLightAngle();
    const auto drawable = [](const LvglInnerEffect &e) {
        if (e.gradientGlow)
            return false;
        const QRgb rgb = e.color.rgb() & 0xFFFFFF;
        switch (e.blendMode) {
        case QPsdBlend::Normal:
        case QPsdBlend::Invalid:
            return true;
        case QPsdBlend::Multiply:
            return rgb == 0;
        case QPsdBlend::Screen:
            return rgb == 0xFFFFFF;
        default:
            return false;
        }
    };
    const auto hex = [](const QColor &c) {
        return u"0x%1"_s.arg(c.rgb() & 0xFFFFFF, 6, 16, QChar('0'));
    };
    QList<Element> children;
    // A child with the effect color as background and (width > 0) box shadow
    const auto addChild = [&](const LvglInnerEffect &e, const QRect &r, int width, int spread) {
        if (r.width() <= 0 || r.height() <= 0)
            return;
        Element child;
        child.type = "lv_obj";
        outputRect(r, &child);
        const QString opa = QString::number(qRound(e.opacity * 255));
        child.attributes.insert("style_bg_color", hex(e.color));
        child.attributes.insert("style_bg_opa", opa);
        child.attributes.insert("style_border_width", "0");
        child.attributes.insert("style_radius", "0");
        child.attributes.insert("style_pad_all", "0");
        if (width > 0) {
            child.attributes.insert("style_shadow_width", QString::number(width));
            if (spread != 0)
                child.attributes.insert("style_shadow_spread", QString::number(spread));
            child.attributes.insert("style_shadow_color", hex(e.color));
            child.attributes.insert("style_shadow_opa", opa);
        }
        children.append(child);
    };
    const auto reportDetails = [&](const LvglInnerEffect &e) {
        const QString name = e.glow ? u"inner glow"_s : u"inner shadow"_s;
        if (e.noise > 0)
            reportUnsupported(item, u"%1 effect noise"_s.arg(name));
        if (!e.linearContour)
            reportUnsupported(item, u"%1 effect contour"_s.arg(name));
    };

    // A core of the effect color with the shadow around it. LVGL cuts the
    // shadow out 1 px inside the object: under a translucent background that
    // pixel would show twice, so the background is an object of its own that
    // fills the cut-out
    const auto addCore = [&](const LvglInnerEffect &e, const QRect &core, int width, int spread) {
        addChild(e, core, width, spread);
        if (e.opacity < 1) {
            children.last().attributes.insert("style_bg_opa", "0");
            addChild(e, core.adjusted(1, 1, -1, -1), 0, 0);
        }
    };
    // Four strips covering everything outside inner (element coordinates),
    // standing back from it by inset, which their shadow's spread makes up for
    const auto addStrips = [&](const LvglInnerEffect &e, const QRect &inner, int width, int spread, int inset) {
        const int t = width + spread + 2 * inset + qAbs(inner.x()) + qAbs(inner.y()) + 2;
        const int top = inner.y();
        const int bottom = inner.y() + inner.height();
        const int left = inner.x();
        const int right = inner.x() + inner.width();
        const auto addStrip = [&](const QRect &strip) {
            // The two at the sides are as high as inner
            const int back = qMin(inset, (qMin(strip.width(), strip.height()) - 1) / 2);
            const QRect core = strip.adjusted(back, back, -back, -back);
            addCore(e, core, width, spread + back);
            // No background where the layer box clips it away
            const QRect fill = core.adjusted(1, 1, -1, -1);
            if (e.opacity < 1 && !fill.isEmpty() && !fill.intersects(QRect(0, 0, w, h)))
                children.removeLast();
        };
        addStrip(QRect(-t, -t, w + 2 * t, top + t));
        addStrip(QRect(-t, bottom, w + 2 * t, h + t - bottom));
        addStrip(QRect(-t, top, left + t, inner.height()));
        addStrip(QRect(right, top, w + t - right, inner.height()));
    };

    // The satin first: Photoshop draws the inner glow and shadow above it
    const auto satin = lvglInvertedSatin(item);
    if (satin && drawable(*satin)) {
        const LvglInnerEffect &e = *satin;
        const qreal a = qDegreesToRadians(e.angle);
        const int width = qMax(1, qRound(lvglShadowBlurScale * e.size * unitScale));
        const int spread = width / 2;
        const int insetX = qRound(qAbs(e.distance * std::cos(a)) * unitScale) + spread;
        const int insetY = qRound(qAbs(e.distance * std::sin(a)) * unitScale) + spread;
        if (w > 2 * insetX && h > 2 * insetY) {
            addChild(e, QRect(0, 0, w, h), 0, 0);
            const int dx = qRound(e.distance * std::cos(a) * unitScale);
            const int dy = qRound(-e.distance * std::sin(a) * unitScale);
            children.last().note = u"satin"_s;
            children.last().attributes.insert("satin_mask", QStringList { QString::number(w), QString::number(h),
                QString::number(dx), QString::number(dy), QString::number(width) }.join(u", "_s));
            usesSatin = true;
            drawn.satin = true;
            if (!e.linearContour)
                reportUnsupported(item, u"satin effect contour"_s);
        }
    }

    // The inner glow before the inner shadow, which Photoshop draws above it
    auto glows = lvglInnerEffects(item, true, globalAngle);
    bool blendedGlow = false;
    if (!glows.isEmpty() && !drawable(glows.first()) && drawn.flatColor) {
        LvglInnerEffect &e = glows.first();
        const bool strokedTranslucent = element->attributes.contains("style_opa")
            && lvglLayerEffects(item).contains(LvglEffect::Stroke);
        if (e.center && e.softer && qFuzzyIsNull(e.choke) && !e.gradientGlow && !strokedTranslucent
            && !lvglLayerEffects(item).contains(LvglEffect::Satin)) {
            // Its field fades to the edge: never at full opacity throughout
            if (const auto color = lvglBlendedColor(*drawn.flatColor, e.color, e.blendMode, false)) {
                e.color = *color;
                e.blendMode = QPsdBlend::Normal;
                blendedGlow = true;
            }
        }
    }
    if (!glows.isEmpty() && drawable(glows.first())) {
        const LvglInnerEffect &e = glows.first();
        const int choke = qRound(e.size * e.choke * unitScale);
        const qreal blur = e.size * (1 - e.choke) * unitScale;
        const int width = qMax(1, qRound(lvglShadowBlurScale * blur));
        if (e.center) {
            const int inset = qRound(blur);
            if (w > 2 * inset && h > 2 * inset) {
                const QRect core(inset, inset, w - 2 * inset, h - 2 * inset);
                addCore(e, core, width, inset);
                drawn.innerGlow = true;
            }
        } else if (w > 2 * choke && h > 2 * choke) {
            addStrips(e, QRect(choke, choke, w - 2 * choke, h - 2 * choke), width, qRound(blur / 2), 0);
            drawn.innerGlow = true;
        }
        if (drawn.innerGlow)
            reportDetails(e);
    }

    const auto shadows = lvglInnerEffects(item, false, globalAngle);
    if (!shadows.isEmpty() && drawable(shadows.first())) {
        const LvglInnerEffect &e = shadows.first();
        const qreal a = qDegreesToRadians(e.angle);
        const int dx = qRound(-std::cos(a) * e.distance * unitScale);
        const int dy = qRound(std::sin(a) * e.distance * unitScale);
        const int choke = qRound(e.size * e.choke * unitScale);
        const int width = qMax(1, qRound(lvglShadowBlurScale * e.size * (1 - e.choke) * unitScale));
        if (w > 2 * choke && h > 2 * choke) {
            addStrips(e, QRect(dx + choke, dy + choke, w - 2 * choke, h - 2 * choke), width, 0, (width + 1) / 2);
            drawn.innerShadow = true;
            reportDetails(e);
            if (shadows.size() > 1)
                reportUnsupported(item, lvglEffectName(LvglEffect::InnerShadow));
        }
    }

    // The bevel above them all (bevelStrips). Not drawn with a stroke effect,
    // which Photoshop's order with the bevel is not calibrated for, and left
    // reported when it is drawn with values that are not calibrated or when
    // the half outside the layer, which is not drawn, would show on the canvas
    const auto bevel = lvglBevel(item, globalAngle, model()->guiLayerTreeItemModel()->globalLightAltitude());
    bool bevelDrawn = false;
    if (bevel && drawable(bevel->highlight) && drawable(bevel->shadow)
        && !lvglLayerEffects(item).contains(LvglEffect::Stroke)) {
        const QList<Element> strips = bevelStrips(item, *bevel, w, h);
        children.append(strips);
        bevelDrawn = !strips.isEmpty();
        drawn.bevel = bevelDrawn && bevel->calibrated
                      && (!bevel->outside || item->rect().contains(QRect(QPoint(0, 0), canvasSize())));
    }

    if (children.isEmpty())
        return;
    // The layer opacity applies to the layer and its satin or glow as a whole:
    // style_opa would scale each of them. A stroke wraps the object and takes
    // style_opa with it (wrapBorder, outputStrokeEffect)
    const QPsdBorder *border = item->border();
    if ((drawn.satin || bevelDrawn || (blendedGlow && drawn.innerGlow)) && element->attributes.contains("style_opa")
        && !(border && border->isEnable()))
        element->attributes.insert("style_opa_layered", element->attributes.take("style_opa"));
    // The strips stand outside the box: keep it from scrolling to them
    element->attributes.insert("style_pad_all", "0");
    element->attributes.insert("scrollable", "false");
    element->attributes.insert("scrollbar_mode", "off");
    element->children.append(children);
}

// Photoshop paints the stroke effect over the pattern overlay. A stroke outside
// the box never meets the overlay's child; one that reaches into the box does:
// - on a box shape (outputStrokeEffect) LVGL draws the children over the inner
//   half of a centred solid outline, and an inside stroke, solid or linear
//   gradient, is not drawn at all on an object with children;
// - on an image (wrapBorder) the border is drawn over the image and its children:
//   no conflict.
// The stroke is drawn then and the overlay stays reported. A stroke LVGL does
// not draw in any case (reported itself) does not matter.
bool QPsdExporterLvglPlugin::strokeConflictsWithPatternOverlay(const QPsdAbstractLayerItem *item) const
{
    const auto normal = [](const QPsdBorder &border) {
        return border.blendMode() == QPsdBlend::Normal || border.blendMode() == QPsdBlend::Invalid;
    };
    if (item->type() == QPsdAbstractLayerItem::Image)
        return false;
    const auto descriptor = lvglStrokeDescriptor(item);
    if (!descriptor || !lvglLayerEffects(item).contains(LvglEffect::Stroke))
        return false;
    const QPsdBorder border(*descriptor);
    if (!normal(border) || qRound(border.size() * unitScale) <= 0)
        return false;
    if (border.fillType() == QPsdBorder::Solid)
        return border.position() != QPsdBorder::Outer;
    return border.fillType() == QPsdBorder::Gradient && border.gradientType() == "Lnr "
            && border.position() == QPsdBorder::Inner;
}

// Photoshop paints a pattern overlay over every pixel of the layer, under its
// gradient overlay, color overlay, inner effects and stroke. Over a layer
// whose alpha is its box (the callers check that) LVGL draws it as the tiled
// child patternTileChild gives, laid out from the document origin, with the
// effect's opacity as style_bg_image_opa and its blend mode where LVGL has it
// exactly (lvglBlendForm Single). Not drawn, and reported by reportOmissions
// as "pattern overlay effect": another blend mode (or a non-Normal one over a
// fill opacity below 100%, which Photoshop blends with the unfaded pixels), a
// layer blend mode other than Normal (Photoshop blends layer and overlay
// together with it), a moved pattern (phase), a scaled export, an image whose
// color overlay is drawn as its recolor, which the child would cover, a fill
// opacity that is drawn as part of style_opa (Photoshop does not fade the
// overlay with it), and a stroke the child would cover
// (strokeConflictsWithPatternOverlay).
// Calibrated against the Photoshop composite of psd-zoo
// effect/pattern_overlay_angle.psd.
void QPsdExporterLvglPlugin::outputPatternOverlay(const QPsdAbstractLayerItem *item, Element *element) const
{
    const QPsdPatternFill *pattern = item->patternFill();
    if (!pattern || !lvglLayerEffects(item).contains(LvglEffect::PatternOverlay))
        return;
    if (imageScaling || !qFuzzyCompare(horizontalScale, 1.0) || !qFuzzyCompare(verticalScale, 1.0))
        return;
    if (!lvglIsPlainBlend(item->record().blendMode()) || drawn.colorOverlay || !pattern->phase().isNull())
        return;
    // Without other effects displayOpacity() has the fill opacity in it
    if (item->fillOpacity() < 1.0 && !computeEffectiveOpacity(item).hasEffects)
        return;
    if (strokeConflictsWithPatternOverlay(item))
        return;
    QString blendMode;
    if (pattern->blendMode() != QPsdBlend::Normal && pattern->blendMode() != QPsdBlend::Invalid) {
        const BlendForm form = lvglBlendForm(pattern->blendMode());
        if (form.recipe != BlendForm::Single || !form.exact || item->fillOpacity() < 1.0)
            return;
        blendMode = form.mode;
    }

    auto child = patternTileChild({ pattern->patternID(), pattern->scale() / 100.0, pattern->angle(), QPointF(0, 0),
                                    qBound(0.0, pattern->opacity(), 1.0) },
                                  item->rect());
    if (!child)
        return;
    if (!blendMode.isEmpty())
        child->attributes.insert("blend_mode", blendMode);

    // The layer opacity applies to the layer and the overlay as a whole
    if (element->attributes.contains("style_opa"))
        element->attributes.insert("style_opa_layered", element->attributes.take("style_opa"));
    // Clip the child, which reaches outside the box, without scrolling to it
    element->attributes.insert("style_pad_all", "0");
    element->attributes.insert("scrollable", "false");
    element->attributes.insert("scrollbar_mode", "off");
    element->children.append(*child);
    drawn.patternOverlay = true;
}

// Photoshop paints a gradient overlay over every pixel of the layer, under
// its color overlay, inner glow, inner shadow and stroke. Over a layer whose
// alpha is its box (every pixel opaque, no layer or vector mask, not a
// placed layer) LVGL draws it as a full-size child of the lv_image with the
// overlay's gradient as bg_grad (makeGradientDef: the geometry of
// QPsdAbstractLayerItem::gradient(), as for shapes), its opacity as bg_opa
// and its blend mode where LVGL has it exactly (lvglBlendForm Single: Normal,
// Multiply, Linear Dodge, Subtract, Difference). It is not drawn, and
// saveLayerImage reports it as "gradient overlay effect", for a diamond
// overlay, one not aligned with the layer, several overlays, another blend
// mode (or a non-Normal one over a fill opacity below 100%, which Photoshop
// blends with the unfaded pixels), a layer blend mode other than Normal
// (Photoshop blends layer and overlay together with it), a color overlay
// (drawn as the image recolor, which would sit under the child) and scaled
// images. Calibrated against the Photoshop composites of psd-zoo.
QPsdExporterLvglPlugin::PixelGradientOverlay QPsdExporterLvglPlugin::pixelGradientOverlay(const QPsdImageLayerItem *image) const
{
    PixelGradientOverlay ret;
    if (!image || imageScaling || !image->hasGradientOverlay() || !image->gradient())
        return ret;
    if (!image->layerMask().isNull() || image->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None
        || !image->linkedFile().type.isEmpty() || !lvglOpaqueImage(image->image()))
        return ret;
    if (!lvglIsPlainBlend(image->record().blendMode()))
        return ret;
    const auto overlays = lvglGradientOverlays(image);
    if (overlays.size() != 1)
        return ret;
    const auto effects = lvglLayerEffects(image);
    if (effects.contains(LvglEffect::ColorOverlay))
        return ret;
    const auto data = overlays.first();
    if (data.value("Type").value<QPsdEnum>().value() == "Dmnd" || !data.value("Algn", true).toBool())
        return ret;
    const QByteArray mode = data.value("Md  ").value<QPsdEnum>().value();
    const QPsdBlend::Mode blend = mode.isEmpty() ? QPsdBlend::Normal : QPsdBlend::from(mode);
    if (blend != QPsdBlend::Normal && blend != QPsdBlend::Invalid) {
        const BlendForm form = lvglBlendForm(blend);
        if (form.recipe != BlendForm::Single || !form.exact || image->fillOpacity() < 1.0)
            return ret;
        ret.blendMode = form.mode;
    }
    ret.opa = qRound(qBound(0.0, lvglDescriptorNumber(data, "Opct", 100) / 100.0, 1.0) * 255);
    if (ret.opa <= 0)
        return ret;
    ret.gradient = image->gradient();
    return ret;
}

void QPsdExporterLvglPlugin::outputPixelGradientOverlay(const QPsdImageLayerItem *image, const PixelGradientOverlay &overlay,
                                                        Element *element) const
{
    const int w = element->attributes.value("width").toInt();
    const int h = element->attributes.value("height").toInt();
    if (w <= 0 || h <= 0) {
        reportUnsupported(image, lvglEffectName(LvglEffect::GradientOverlay));
        return;
    }
    Element child;
    child.type = "lv_obj";
    outputRect(QRect(0, 0, w, h), &child);
    const QString gradName = generateGradientName(image->name());
    exportedGradients.append(makeGradientDef(gradName, overlay.gradient));
    child.attributes.insert("style_bg_opa", QString::number(overlay.opa));
    child.attributes.insert("style_bg_grad", gradName);
    child.attributes.insert("style_border_width", "0");
    child.attributes.insert("style_radius", "0");
    child.attributes.insert("style_pad_all", "0");
    if (!overlay.blendMode.isEmpty())
        child.attributes.insert("blend_mode", overlay.blendMode);
    // The layer opacity applies to the pixels and the overlay as a whole:
    // style_opa would scale each of them; a stroke wraps the image and
    // takes style_opa with it (wrapBorder), which scales both as well
    const QPsdBorder *border = image->border();
    if (element->attributes.contains("style_opa") && !(border && border->isEnable()))
        element->attributes.insert("style_opa_layered", element->attributes.take("style_opa"));
    element->attributes.insert("style_pad_all", "0");
    element->attributes.insert("scrollable", "false");
    element->attributes.insert("scrollbar_mode", "off");
    element->children.append(child);
    drawn.gradientOverlay = true;
}

// The drop shadow or outer glow of a pixel layer whose alpha is its box
// (the caller checks that) as the box shadow of its lv_image; element is the
// finished image, or the container wrapBorder put around it. Photoshop's drop
// shadow is cast by the layer without its stroke (effect/multiple_effects):
// the spread takes the stroke's growth back. LVGL draws the shadow
// under the whole box, where Photoshop knocks it out: it is not drawn, and
// stays reported, where it would show through (a fill opacity below 100%, a
// translucent stroke). The same goes for a layer blend mode other than
// Normal, which LVGL would apply to the shadow too, for an image scaled
// unevenly, which does not fill its box, and for an interactive layer, whose
// touch area (traverseTree) is exactly its box and clips what is outside.
void QPsdExporterLvglPlugin::outputPixelBoxShadow(const QModelIndex &index, const QPsdImageLayerItem *image,
                                                  Element *element) const
{
    const auto hint = model()->layerHint(index);
    if (hint.interactive && !toSnakeCase(hint.id).isEmpty())
        return;
    if (image->fillOpacity() < 1.0 || !lvglIsPlainBlend(image->record().blendMode()))
        return;
    if (imageScaling && !qFuzzyCompare(horizontalScale, verticalScale))
        return;
    if (drawn.stroke && image->border()->opacity() < 1.0)
        return;
    outputBoxShadow(image, element);
    if (drawn.stroke && drawn.dropShadow && element->attributes.contains("style_shadow_width")) {
        // The container's last child is the image
        const int growth = (element->attributes.value("width").toInt()
                            - element->children.last().attributes.value("width").toInt()) / 2;
        if (growth > 0)
            element->attributes.insert("style_shadow_spread",
                                       QString::number(element->attributes.value("style_shadow_spread").toInt() - growth));
    }
    // The layer opacity applies to the layer and its shadow as a whole
    if (element->attributes.contains("style_shadow_width") && element->attributes.contains("style_opa"))
        element->attributes.insert("style_opa_layered", element->attributes.take("style_opa"));
}

// A wider image layer is cut into PNGs of at most lvglMaxImageWidth, each an
// lv_image at its offset in a plain container at the layer's box: the same
// pixels, only sliced. Not split, so left as outputImage() draws it and
// reported as "image width over 16383 px": a rotated or scaled layer, and one
// whose effects, vector mask, clipped layers, blur or multi-pass blend mode
// need the layer as one object. A raster layer mask is already in the pixels.
bool QPsdExporterLvglPlugin::outputImageTiles(const QModelIndex &imageIndex, const QPsdImageLayerItem *image,
                                              Element *element) const
{
    // The size of the image saveLayerImage() writes
    QSize size = image->image().size();
    QSize source; // of the linked file of a placed layer
    if (!image->linkedFile().type.isEmpty()) {
        const QImage linked = image->linkedImage();
        if (!linked.isNull())
            size = source = linked.size();
    }
    if (imageScaling) {
        size.scale(QSize(image->rect().width() * horizontalScale, image->rect().height() * verticalScale),
                   Qt::KeepAspectRatio);
    }
    if (size.width() <= lvglMaxImageWidth)
        return false;

    const auto effects = lvglLayerEffects(image);
    const bool oneColorOverlayAtMost = std::all_of(effects.cbegin(), effects.cend(), [](LvglEffect effect) {
        return effect == LvglEffect::ColorOverlay; // image recolor, per pixel
    });
    const auto blend = nativeBlendMode(imageIndex).recipe;
    // The tiles are placed pixel for pixel in the layer's box
    const bool splittable = size == image->rect().size()
        && (source.isEmpty() || !lvglPlacedTransform(image, source).placed)
        && oneColorOverlayAtMost && !(image->border() && image->border()->isEnable())
        && image->vectorMask().type == QPsdAbstractLayerItem::PathInfo::None
        && image->layerBlur() <= 0 && clippedLayers(imageIndex).isEmpty()
        && (blend == BlendForm::None || blend == BlendForm::Single);

    // The whole image goes to a scratch directory: only the tiles are exported
    QImage whole;
    QTemporaryDir scratch;
    if (splittable && scratch.isValid()) {
        imageStore = QPsdImageStore(QDir(scratch.path()), "images"_L1);
        const QString name = saveLayerImage(image, LayerImageEffects::OmitInnerEffectsDrawnNatively);
        // Qt refuses to read very large images by default
        const int limit = QImageReader::allocationLimit();
        QImageReader::setAllocationLimit(0);
        if (!name.isEmpty())
            whole.load(scratch.filePath("images/"_L1 + name));
        QImageReader::setAllocationLimit(limit);
        imageStore = QPsdImageStore(dir, "images"_L1);
    }
    if (whole.isNull()) {
        reportUnsupported(image, u"image width over %1 px"_s.arg(lvglMaxImageWidth));
        return false;
    }

    element->type = "lv_obj";
    if (!outputBase(imageIndex, element))
        return false;
    Element tile;
    tile.type = "lv_image";
    // The layer opacity and color overlay go on each tile, which do not overlap
    recolorImage(image, &tile);
    if (element->attributes.contains("style_opa"))
        tile.attributes.insert("style_opa", element->attributes.take("style_opa"));
    if (!appendImageTiles(imageFileName(image->name(), "PNG"_L1), whole, element, tile))
        reportUnsupported(image, u"layer image"_s);
    drawn.layerImage = true;
    return true;
}

// whole as PNGs of at most lvglMaxImageWidth, saved under fileName, each an
// lv_image like tile at its offset in element, which becomes a plain
// container. Returns false when a tile could not be written.
bool QPsdExporterLvglPlugin::appendImageTiles(const QString &fileName, const QImage &whole, Element *element,
                                              Element tile) const
{
    element->attributes.insert("style_bg_opa", "0");
    element->attributes.insert("style_border_width", "0");
    element->attributes.insert("style_pad_all", "0");
    element->attributes.insert("style_radius", "0");
    element->attributes.insert("scrollbar_mode", "off");
    element->attributes.insert("scrollable", "false");
    element->attributes.insert("clickable", "false"); // as an lv_image

    tile.type = "lv_image";
    bool ok = true;
    for (int x = 0; x < whole.width(); x += lvglMaxImageWidth) {
        const int width = qMin(lvglMaxImageWidth, whole.width() - x);
        // Equal names get the image store's _N suffix, equal tiles one file
        const QString name = imageStore.save(fileName, whole.copy(x, 0, width, whole.height()), "PNG");
        if (name.isEmpty()) {
            ok = false;
            continue;
        }
        const QString imageName = QFileInfo(name).completeBaseName();
        const bool known = std::any_of(exportedImages.cbegin(), exportedImages.cend(),
                                       [&](const auto &pair) { return pair.first == imageName; });
        if (!known)
            exportedImages.append(qMakePair(imageName, name));
        outputRect(QRect(x, 0, width, whole.height()), &tile);
        tile.attributes.insert("src", imageName);
        element->children.append(tile);
    }
    return ok;
}

bool QPsdExporterLvglPlugin::outputImage(const QModelIndex &imageIndex, Element *element) const
{
    const auto *image = dynamic_cast<const QPsdImageLayerItem *>(model()->layerItem(imageIndex));
    // The layer image with its layer mask, gradient and fill opacity; the satin
    // and inner glow are drawn or reported here (outputInnerEffects, reportOmissions)
    imageStore = QPsdImageStore(dir, "images"_L1);
    if (outputImageTiles(imageIndex, image, element))
        return true;
    // A gradient overlay drawn natively over the pixels is not reported
    const PixelGradientOverlay overlay = pixelGradientOverlay(image);
    const QString name = saveLayerImage(image, overlay.gradient
                                                   ? LayerImageEffects::OmitInnerEffectsAndGradientOverlayDrawnNatively
                                                   : LayerImageEffects::OmitInnerEffectsDrawnNatively);
    if (name.isEmpty()) {
        // No image file: an empty pixel layer (Photoshop gives it no bounds)
        // has nothing to show. The layer still keeps an object, an empty one
        // at its bounds, so its place, id and visibility stay in the tree;
        // pixels that could not be written are reported, not dropped silently.
        if (!image->image().isNull() && !image->rect().isEmpty())
            reportUnsupported(image, u"layer image"_s);
        element->type = "lv_obj";
        if (!outputBase(imageIndex, element))
            return false;
        element->attributes.insert("style_bg_opa", "0");
        element->attributes.insert("style_border_width", "0");
        return true;
    }
    drawn.layerImage = true;

    const QFileInfo fi(name);
    const QString imageName = fi.completeBaseName();
    exportedImages.append(qMakePair(imageName, name));

    element->type = "lv_image";
    if (!outputBase(imageIndex, element))
        return false;
    element->attributes.insert("src", imageName);
    recolorImage(image, element);

    // saveLayerImage wrote the untransformed linked source of a placed layer
    // (it does so when the source decodes and no image scaling is asked
    // for): lv_image rotates and scales it into its placement natively
    if (!imageScaling && !image->linkedFile().type.isEmpty()) {
        const QImage source = image->linkedImage();
        const auto placed = lvglPlacedTransform(image, source.size());
        if (placed.drawn && image->layerMask().isNull() && !(image->border() && image->border()->isEnable())) {
            auto &attrs = element->attributes;
            attrs.insert("x", QString::number(placed.pos.x()));
            attrs.insert("y", QString::number(placed.pos.y()));
            attrs.insert("width", QString::number(source.width()));
            attrs.insert("height", QString::number(source.height()));
            attrs.insert("image_pivot", u"%1, %2"_s.arg(placed.pivot.x()).arg(placed.pivot.y()));
            if (placed.rotation != 0)
                attrs.insert("image_rotation", QString::number(placed.rotation));
            if (placed.scaleX != 256)
                attrs.insert("image_scale_x", QString::number(placed.scaleX));
            if (placed.scaleY != 256)
                attrs.insert("image_scale_y", QString::number(placed.scaleY));
        } else if (placed.placed) {
            // Drawn untransformed in the layer rect
            reportUnsupported(image, u"transform"_s);
        }
    }

    // The pattern overlay lies under the gradient overlay and the inner
    // effects: its child comes first
    if (image->patternFill() && image->layerMask().isNull()
        && image->vectorMask().type == QPsdAbstractLayerItem::PathInfo::None
        && image->linkedFile().type.isEmpty() && lvglOpaqueImage(image->image()))
        outputPatternOverlay(image, element);

    // Photoshop draws the gradient overlay under the inner glow and the
    // inner shadow: its child comes before theirs
    if (overlay.gradient)
        outputPixelGradientOverlay(image, overlay, element);

    // The inner effects and the box shadow follow the layer's alpha: the
    // image box when every pixel is opaque and no mask cuts it
    const bool opaqueBox = image->layerMask().isNull()
        && image->vectorMask().type == QPsdAbstractLayerItem::PathInfo::None
        && image->linkedFile().type.isEmpty() && lvglOpaqueImage(image->image());
    if (opaqueBox)
        outputInnerEffects(image, element);

    // An LVGL border is one solid colour in Normal mode: a gradient or
    // pattern stroke, or one in another blend mode, is not drawn as one (it
    // would show in the stroke's fallback colour) and stays reported
    const QPsdBorder *border = image->border();
    if (border && border->isEnable() && border->fillType() == QPsdBorder::Solid
        && (border->blendMode() == QPsdBlend::Normal || border->blendMode() == QPsdBlend::Invalid)) {
        drawn.stroke = true;
        wrapBorder(border, element);
    }
    if (opaqueBox)
        outputPixelBoxShadow(imageIndex, image, element);
    return true;
}

// Photoshop's color overlay in another blend mode than Normal has no LVGL form
// over any pixels, but over one flat color its result is one color as well:
// the overlay color blended with the flat one, mixed into it at the overlay's
// opacity. That needs the layer's own pixels right beneath the
// overlay, unfaded and blended in RGB as LVGL has them: no gradient or pattern
// overlay, no fill opacity, no layer blend mode (Photoshop blends layer and
// overlay together with it), an 8 or 16 bit RGB document. The inner glow
// above it (outputInnerEffects) blends with the resulting drawn.flatColor.
bool QPsdExporterLvglPlugin::flatColorOverlay(const QPsdAbstractLayerItem *item, const QColor &base) const
{
    const auto effects = lvglLayerEffects(item);
    if (effects.contains(LvglEffect::GradientOverlay) || effects.contains(LvglEffect::PatternOverlay)
        || item->fillOpacity() < 1.0 || !lvglIsPlainBlend(item->record().blendMode())
        || model()->guiLayerTreeItemModel()->colorMode() != QPsdFileHeader::RGB
        || item->record().imageData().header().depth() == 32)
        return false;
    const auto overlays = lvglColorOverlays(item);
    if (overlays.isEmpty())
        drawn.flatColor = base;
    if (overlays.size() != 1)
        return false;
    const QPsdSofiEffect &overlay = overlays.first();
    const qreal a = qBound(0.0, overlay.opacity(), 1.0);
    const auto color = lvglBlendedColor(base, QColor(overlay.nativeColor()), overlay.blendMode(), a >= 1.0);
    if (!color)
        return false;
    drawn.flatColor = QColor(qRound(base.red() * (1 - a) + color->red() * a),
                             qRound(base.green() * (1 - a) + color->green() * a),
                             qRound(base.blue() * (1 - a) + color->blue() * a));
    return true;
}

// The color overlay of a shape drawn as an lv_obj with one opaque bg_color
// and without a stroke of its own, which Photoshop would paint over too
void QPsdExporterLvglPlugin::outputFlatShapeOverlay(const QPsdShapeLayerItem *shape, Element *element) const
{
    auto &attrs = element->attributes;
    if (shape->brush().style() != Qt::SolidPattern || shape->brush().color().alpha() < 255
        || attrs.contains("style_bg_grad") || attrs.value("style_border_width") != "0"_L1)
        return;
    if (!flatColorOverlay(shape, shape->brush().color()))
        return;
    attrs.insert("style_bg_color", u"0x%1"_s.arg(drawn.flatColor->rgb() & 0xFFFFFF, 6, 16, QChar('0')));
    drawn.colorOverlay = true;
}

// Photoshop's Normal Color Overlay over a layer image is LVGL's image
// recolor: every pixel's color mixed with the overlay color at its opacity,
// the alpha kept. One in another blend mode is drawn over a flat color only
// (flatColorOverlay)
void QPsdExporterLvglPlugin::recolorImage(const QPsdAbstractLayerItem *item, Element *element) const
{
    std::optional<QColor> color;
    qreal opacity = 1;
    if (const auto normal = lvglNormalColorOverlay(item)) {
        color = QColor(normal->nativeColor());
        opacity = normal->opacity();
    }
    // A linked image is drawn from its source, not from these pixels
    const auto *image = dynamic_cast<const QPsdImageLayerItem *>(item);
    if (image && image->linkedFile().type.isEmpty()
        && (!lvglColorOverlays(item).isEmpty() || lvglLayerEffects(item).contains(LvglEffect::InnerGlow))) {
        const auto flat = lvglFlatImageColor(image->image());
        if (flat && flatColorOverlay(item, *flat) && !color)
            color = drawn.flatColor;
    }
    if (!color)
        return;
    element->attributes.insert("style_image_recolor", u"0x%1"_s.arg(color->rgb() & 0xFFFFFF, 6, 16, QChar('0')));
    element->attributes.insert("style_image_recolor_opa",
                               QString::number(qRound(qBound(0.0, opacity, 1.0) * 255)));
    drawn.colorOverlay = true;
}

// Turns element into a bordered container around itself. LVGL lays children
// out inside the border: the child's position counts from there, and keeps its
// box on the canvas. A border that reaches into that box is drawn over the
// child (style_border_post), as Photoshop paints the stroke over the layer.
void QPsdExporterLvglPlugin::wrapBorder(const QPsdBorder *border, Element *element) const
{
    if (!border || !border->isEnable())
        return;
    const int bw = qRound(border->size() * unitScale);
    const int x = element->attributes.value("x").toInt();
    const int y = element->attributes.value("y").toInt();
    const int w = element->attributes.value("width").toInt();
    const int h = element->attributes.value("height").toInt();

    Element wrapper;
    wrapper.type = "lv_obj";
    int grow = 0; // total growth of the container (all sides)
    switch (border->position()) {
    case QPsdBorder::Outer: grow = 2 * bw; break;
    case QPsdBorder::Center: grow = bw; break;
    case QPsdBorder::Inner: break;
    }
    const int off = grow / 2;
    wrapper.attributes.insert("x", QString::number(x - off));
    wrapper.attributes.insert("y", QString::number(y - off));
    wrapper.attributes.insert("width", QString::number(w + grow));
    wrapper.attributes.insert("height", QString::number(h + grow));
    if (element->attributes.contains("style_opa"))
        wrapper.attributes.insert("style_opa", element->attributes.take("style_opa"));
    if (element->attributes.contains("style_opa_layered"))
        wrapper.attributes.insert("style_opa_layered", element->attributes.take("style_opa_layered"));
    if (element->attributes.contains("hidden"))
        wrapper.attributes.insert("hidden", element->attributes.take("hidden"));
    wrapper.attributes.insert("style_bg_opa", "0");
    wrapper.attributes.insert("style_pad_all", "0");
    wrapper.attributes.insert("style_radius", "0");
    wrapper.attributes.insert("scrollbar_mode", "off");
    wrapper.attributes.insert("style_border_width", QString::number(bw));
    wrapper.attributes.insert("style_border_color", u"0x%1"_s.arg(border->color().rgb() & 0xFFFFFF, 6, 16, QChar('0')));
    wrapper.attributes.insert("style_border_opa", QString::number(qRound(border->opacity() * 255)));

    if (border->position() != QPsdBorder::Outer) {
        wrapper.attributes.insert("style_border_post", "true");
        // The child stands over the edge of the content area
        wrapper.attributes.insert("scrollable", "false");
        // Layer and stroke overlap: the layer opacity applies to them as a whole
        if (wrapper.attributes.contains("style_opa"))
            wrapper.attributes.insert("style_opa_layered", wrapper.attributes.take("style_opa"));
    }

    element->attributes.insert("x", QString::number(off - bw));
    element->attributes.insert("y", QString::number(off - bw));
    wrapper.id = element->id;
    element->id = QString();
    wrapper.children.append(*element);
    *element = wrapper;
}

// Photoshop's stroke effect on a box-shaped shape layer (a rectangle, a
// rounded rectangle, a circle), drawn with LVGL's own styles
// (inv-remaining-effects, measured on the Photoshop composites of psd-zoo
// effect/stroke_gradient_smooth.psd and stroke_gradient_stripes.psd):
// - solid, inside: the object's border (inside its box, over the fill);
// - solid, outside: the outline with outline_pad 0; centred: the outline
//   with outline_pad -size/2. LVGL rounds the outline by radius + pad +
//   width, as Photoshop rounds a stroke around a corner;
// - a linear gradient, outside: a container grown by the stroke size with
//   the gradient as its bg_grad, laid over the shape's box as Photoshop lays
//   it, and the shape on top of it (the fill has to be opaque to hide the
//   container's middle); inside: a container of the shape's box with the
//   gradient, and the shape shrunk by the stroke size on top of it (an
//   opaque stroke over an opaque solid fill).
// - a pattern: the pattern's tile under a mask of the stroke, over the shape
//   (wrapPatternStroke), with the corners and the centring of the outline.
// The container takes the shape's id, opacity, visibility, blend mode and
// box shadow (Photoshop casts the shadow from the stroked shape). Left out
// and reported (reportOmissions): a pattern that is missing or moved (phase)
// or in a scaled export, other gradient types and placements, centred gradients, blend modes other than Normal, an inside
// stroke over a shape with its own stroke or with fill or inner-effect
// children, and every stroke after the top-most one.
void QPsdExporterLvglPlugin::outputStrokeEffect(const QPsdAbstractLayerItem *item, Element *element) const
{
    // Read from the layer's effect descriptor, as the other effects
    const auto descriptor = lvglStrokeDescriptor(item);
    if (!descriptor || !lvglLayerEffects(item).contains(LvglEffect::Stroke))
        return;
    const QPsdBorder stroke(*descriptor);
    const QPsdBorder *border = &stroke;
    if (border->blendMode() != QPsdBlend::Normal && border->blendMode() != QPsdBlend::Invalid)
        return;
    const int size = qRound(border->size() * unitScale);
    if (size <= 0) {
        // Nothing to draw
        drawn.stroke = true;
        return;
    }
    auto &attrs = element->attributes;
    const bool hasBorder = attrs.value("style_border_width", "0"_L1) != "0"_L1;
    const bool hasChildren = !element->children.isEmpty();
    const int radius = attrs.value("style_radius").toInt();
    const int opa = qRound(qBound(0.0, border->opacity(), 1.0) * 255);
    // The colour as the layer item converted it (a CMYK colour through the
    // document profile)
    const QColor color = item->border() ? item->border()->color() : border->color();
    const QString hex = u"0x%1"_s.arg(color.rgb() & 0xFFFFFF, 6, 16, QChar('0'));

    if (border->fillType() == QPsdBorder::Solid) {
        int grow = 0; // how far the stroke reaches outside the box
        switch (border->position()) {
        case QPsdBorder::Inner:
            // The border moves LVGL's content area: fill children and
            // inner-effect strips would move with it
            if (hasBorder || hasChildren)
                return;
            attrs.insert("style_border_width", QString::number(size));
            attrs.insert("style_border_color", hex);
            attrs.insert("style_border_opa", QString::number(opa));
            break;
        case QPsdBorder::Outer:
        case QPsdBorder::Center: {
            const int pad = border->position() == QPsdBorder::Outer ? 0 : -(size / 2);
            grow = size + pad;
            attrs.insert("style_outline_width", QString::number(size));
            attrs.insert("style_outline_pad", QString::number(pad));
            attrs.insert("style_outline_color", hex);
            attrs.insert("style_outline_opa", QString::number(opa));
            break; }
        }
        // The shadow is cast by the stroked shape
        if (grow > 0 && attrs.contains("style_shadow_width"))
            attrs.insert("style_shadow_spread", QString::number(attrs.value("style_shadow_spread").toInt() + grow));
        drawn.stroke = true;
        return;
    }

    if (border->fillType() == QPsdBorder::Pattern) {
        const QPsdPatternFill *pattern = border->patternFill();
        // Without a fill there is no shape to stroke
        const bool empty = attrs.value("style_bg_opa") == "0"_L1 && !hasChildren && !hasBorder;
        // The effect stores its phase as unit floats, which
        // QPsdPatternFill::phase() does not read
        const auto phase = descriptor->data().value("phase").value<QPsdDescriptor>().data();
        const bool moved = lvglDescriptorNumber(phase, "Hrzn") != 0 || lvglDescriptorNumber(phase, "Vrtc") != 0;
        if (!pattern || moved || empty || imageScaling
            || !qFuzzyCompare(horizontalScale, 1.0) || !qFuzzyCompare(verticalScale, 1.0))
            return;
        const QRect shapeBox(attrs.value("x").toInt(), attrs.value("y").toInt(),
                             attrs.value("width").toInt(), attrs.value("height").toInt());
        // How far the stroke reaches outside the box, as the outline above
        const int grow = border->position() == QPsdBorder::Inner ? 0
                : border->position() == QPsdBorder::Outer ? size : size - size / 2;
        PatternStroke ring;
        ring.width = size;
        ring.position = border->position();
        // The half pixel of a centred odd size
        const qreal d = ring.position == QPsdBorder::Center ? grow - size / 2.0 : 0;
        const QRectF line = QRectF(shapeBox).adjusted(-d, -d, d, d);
        if (radius > 0)
            ring.path.addRoundedRect(line, radius + d, radius + d);
        else
            ring.path.addRect(line);
        ring.pen.setJoinStyle(Qt::RoundJoin);
        ring.tile = { pattern->patternID(), pattern->scale() / 100.0, pattern->angle(), QPointF(0, 0),
                      qBound(0.0, border->opacity(), 1.0) };
        if (wrapPatternStroke(ring, shapeBox.adjusted(-grow, -grow, grow, grow), element)) {
            // The box shadow, which moved to the container
            element->attributes.insert("style_radius", QString::number(radius + grow));
            drawn.stroke = true;
        }
        return;
    }

    if (border->fillType() != QPsdBorder::Gradient || border->gradientType() != "Lnr ")
        return;
    // Aligned with the layer and not moved: the gradient spans the shape's box
    const auto data = descriptor->data();
    if (!data.value("Algn", true).toBool())
        return;
    if (data.value("Ofst").canConvert<QPsdDescriptor>()) {
        const auto offset = data.value("Ofst").value<QPsdDescriptor>().data();
        if (qAbs(lvglDescriptorNumber(offset, "Hrzn")) > 0.01 || qAbs(lvglDescriptorNumber(offset, "Vrtc")) > 0.01)
            return;
    }
    const auto spec = QtPsdGui::gradientSpecFromDescriptor(border->gradient(), border->gradientMethod(),
                                                          border->isGradientReversed());
    if (spec.colorStops.isEmpty())
        return;
    const QGradientStops stops = QtPsdGui::gradientStops(spec);
    const bool opaqueStops = std::all_of(stops.cbegin(), stops.cend(),
                                         [](const QGradientStop &s) { return s.second.alpha() == 255; });
    const bool opaqueFill = [&] {
        if (attrs.value("style_bg_opa") != "255"_L1)
            return false;
        const QString grad = attrs.value("style_bg_grad");
        if (grad.isEmpty())
            return true;
        for (const auto &def : std::as_const(exportedGradients)) {
            if (def.name == grad)
                return std::all_of(def.stops.cbegin(), def.stops.cend(),
                                   [](const GradientStop &s) { return s.opa == 255; });
        }
        return false;
    }();
    if (!opaqueFill)
        return;

    const int x = attrs.value("x").toInt();
    const int y = attrs.value("y").toInt();
    const int w = attrs.value("width").toInt();
    const int h = attrs.value("height").toInt();
    QRect wrapperRect;  // on the canvas
    QRect shapeRect;    // the shape inside the container
    int wrapperRadius = radius;
    switch (border->position()) {
    case QPsdBorder::Outer:
        wrapperRect = QRect(x - size, y - size, w + 2 * size, h + 2 * size);
        shapeRect = QRect(size, size, w, h);
        wrapperRadius = radius + size;
        break;
    case QPsdBorder::Inner:
        // The shape shrinks to the inside of the stroke: its own stroke,
        // children and gradient would not follow
        if (hasBorder || hasChildren || attrs.contains("style_bg_grad") || !opaqueStops || opa < 255
            || w <= 2 * size || h <= 2 * size)
            return;
        wrapperRect = QRect(x, y, w, h);
        shapeRect = QRect(size, size, w - 2 * size, h - 2 * size);
        break;
    case QPsdBorder::Center:
        return;
    }

    // Photoshop's linear gradient over the shape's box: through its centre,
    // as long as the box projected on the gradient direction, times the scale
    const QRectF box(border->position() == QPsdBorder::Outer ? QPointF(size, size) : QPointF(0, 0), QSizeF(w, h));
    const qreal a = qDegreesToRadians(border->gradientAngle());
    const QPointF dir(std::cos(a), -std::sin(a));
    const qreal length = (qAbs(w * std::cos(a)) + qAbs(h * std::sin(a))) * border->gradientScale();
    QLinearGradient gradient(box.center() - dir * length / 2, box.center() + dir * length / 2);
    gradient.setStops(stops);
    const QString gradName = generateGradientName(item->name());
    exportedGradients.append(makeGradientDef(gradName, &gradient));

    Element wrapper;
    wrapper.type = "lv_obj";
    wrapper.id = element->id;
    element->id = QString();
    wrapper.attributes.insert("x", QString::number(wrapperRect.x()));
    wrapper.attributes.insert("y", QString::number(wrapperRect.y()));
    wrapper.attributes.insert("width", QString::number(wrapperRect.width()));
    wrapper.attributes.insert("height", QString::number(wrapperRect.height()));
    for (const char *key : { "hidden", "blend_mode", "style_opa_layered", "style_shadow_width", "style_shadow_spread",
                             "style_shadow_offset_x", "style_shadow_offset_y", "style_shadow_color",
                             "style_shadow_opa" }) {
        if (attrs.contains(QLatin1StringView(key)))
            wrapper.attributes.insert(QLatin1StringView(key), attrs.take(QLatin1StringView(key)));
    }
    // The layer opacity applies to the stroked shape as a whole: the shape
    // overlaps the gradient, so it is composed in a layer first
    if (attrs.contains("style_opa"_L1))
        wrapper.attributes.insert("style_opa_layered", attrs.take("style_opa"_L1));
    wrapper.attributes.insert("style_bg_opa", QString::number(opa));
    wrapper.attributes.insert("style_bg_grad", gradName);
    wrapper.attributes.insert("style_border_width", "0");
    wrapper.attributes.insert("style_pad_all", "0");
    wrapper.attributes.insert("style_radius", QString::number(wrapperRadius));
    wrapper.attributes.insert("scrollable", "false");
    wrapper.attributes.insert("scrollbar_mode", "off");

    attrs.insert("x", QString::number(shapeRect.x()));
    attrs.insert("y", QString::number(shapeRect.y()));
    attrs.insert("width", QString::number(shapeRect.width()));
    attrs.insert("height", QString::number(shapeRect.height()));
    if (border->position() == QPsdBorder::Inner && radius > 0)
        attrs.insert("style_radius", QString::number(qMax(0, radius - size)));
    wrapper.children.append(*element);
    *element = wrapper;
    drawn.stroke = true;
}

QString QPsdExporterLvglPlugin::generateGradientName(const QString &layerName) const
{
    QString base = toSnakeCase(layerName);
    if (base.isEmpty())
        base = "grad"_L1;
    return u"%1_%2"_s.arg(base).arg(gradientCounter++);
}

QPsdExporterLvglPlugin::GradientDef QPsdExporterLvglPlugin::makeGradientDef(const QString &name, const QGradient *gradient) const
{
    GradientDef def;
    def.name = name;

    // Convert stops
    for (const auto &stop : gradient->stops()) {
        GradientStop gs;
        gs.offset = qRound(stop.first * 255);
        gs.rgb = stop.second.rgb() & 0xFFFFFF;
        gs.opa = stop.second.alpha();
        def.stops.append(gs);
    }

    switch (gradient->type()) {
    case QGradient::LinearGradient: {
        def.type = GradientDef::Linear;
        const auto *lg = static_cast<const QLinearGradient *>(gradient);
        QPointF s = lg->start();
        QPointF e = lg->finalStop();
        // LVGL's software renderer requires start <= end for proper rendering.
        // If the gradient direction is reversed, swap start/end and invert stop offsets.
        bool needsReverse = false;
        if (qFuzzyCompare(s.x(), e.x())) {
            // Vertical gradient: check y direction
            needsReverse = (s.y() > e.y());
        } else {
            // Use the dominant axis
            needsReverse = (s.x() > e.x());
        }
        if (needsReverse) {
            std::swap(s, e);
            for (auto &stop : def.stops)
                stop.offset = 255 - stop.offset;
            std::reverse(def.stops.begin(), def.stops.end());
        }
        def.p1x = qRound(s.x());
        def.p1y = qRound(s.y());
        def.p2x = qRound(e.x());
        def.p2y = qRound(e.y());
        break; }
    case QGradient::RadialGradient: {
        def.type = GradientDef::Radial;
        const auto *rg = static_cast<const QRadialGradient *>(gradient);
        def.p1x = qRound(rg->center().x());
        def.p1y = qRound(rg->center().y());
        // edge point: center + radius in the x direction
        def.p2x = qRound(rg->center().x() + rg->radius());
        def.p2y = qRound(rg->center().y());
        break; }
    case QGradient::ConicalGradient: {
        def.type = GradientDef::Conical;
        const auto *cg = static_cast<const QConicalGradient *>(gradient);
        def.p1x = qRound(cg->center().x());
        def.p1y = qRound(cg->center().y());
        // Photoshop's angle (and Qt's) is counter-clockwise on screen, LVGL
        // measures clockwise from +x (lv_atan2 with y down): the sweep starts
        // at 360 - angle and runs clockwise over 360 degrees
        def.p2x = ((360 - qRound(cg->angle())) % 360 + 360) % 360;
        def.p2y = def.p2x + 360;
        // LVGL uses clockwise like PSD, but Qt uses counter-clockwise.
        // brushFromGdFl reversed the stops for Qt — undo for LVGL.
        for (auto &stop : def.stops)
            stop.offset = 255 - stop.offset;
        std::reverse(def.stops.begin(), def.stops.end());
        break; }
    default:
        def.type = GradientDef::Linear;
        break;
    }

    return def;
}

// Photoshop's reflected gradient runs from position 0 at the centre to 1 at
// both ends of the line (QPsdShapeLayerItem::FillGradient). brush() holds it
// as a mirrored ramp over the whole line, which leaves 4 of LVGL's 8 stops
// per half; here the 8 stops sample the half ramp from the centre to one end
// and LV_GRAD_EXTEND_REFLECT mirrors it (inv-gradients fix 2). Coordinates
// are relative to the layer rect, as the QGradient's of makeGradientDef.
QPsdExporterLvglPlugin::GradientDef QPsdExporterLvglPlugin::reflectedGradientDef(const QString &name,
                                                                                const QPsdShapeLayerItem::FillGradient &fill) const
{
    GradientDef def;
    def.name = name;
    def.type = GradientDef::Linear;
    def.reflect = true;
    def.stops = lvglGradientStopsFromLut(fill.lut, fill.stripes, fill.breaks);
    const qreal a = qDegreesToRadians(fill.angle);
    // 0 degrees = left to right, 90 degrees = bottom to top
    QPointF dir(std::cos(a), -std::sin(a));
    // Either end gives the same mirror; keep the end right of (or below)
    // the centre as the other linear gradients do
    if (dir.x() < -1e-9 || (std::abs(dir.x()) <= 1e-9 && dir.y() < 0))
        dir = -dir;
    const QPointF end = fill.center + dir * fill.extent;
    def.p1x = qRound(fill.center.x());
    def.p1y = qRound(fill.center.y());
    def.p2x = qRound(end.x());
    def.p2y = qRound(end.y());
    return def;
}

// LVGL 9.4 has no diamond gradient. Photoshop's diamond is the L1 distance
// from the centre, t = (|dx| + |dy|) / extent, which is linear inside each
// quadrant: four lv_obj children (no padding, border or radius; the parent
// clips them) each draw the linear gradient from the centre along (+-1, +-1)
// to the point where t = 1, (+-extent/2, +-extent/2). Photoshop samples at
// integer pixel coordinates, as LVGL's gradient does. A rotation by a right
// angle leaves the L1 distance unchanged; other angles are reported by
// outputShape (inv-gradients fix 1, calibrated on the Photoshop composites
// of psd-zoo fill/gradient_diamond.psd and gradient_interp_perceptual_diamond.psd).
void QPsdExporterLvglPlugin::outputDiamondQuadrants(const QPsdShapeLayerItem *shape,
                                                    const QPsdShapeLayerItem::FillGradient &fill,
                                                    const QRect &box, int inset, Element *el) const
{
    // The centre in el's coordinates (fill.center is relative to the layer rect)
    const QPointF c = fill.center + QPointF(shape->rect().topLeft() - box.topLeft());
    const int w = box.width();
    const int h = box.height();
    // Pixels left of (above) the centre belong to the left (top) quadrants
    const int splitX = qBound(0, qCeil(c.x()), w);
    const int splitY = qBound(0, qCeil(c.y()), h);
    const qreal k = fill.extent / 2;
    const QList<GradientStop> stops = lvglGradientStopsFromLut(fill.lut, fill.stripes, fill.breaks);
    prepareFillChildren(el, inset);

    for (int sy : { -1, 1 }) {
        for (int sx : { -1, 1 }) {
            const QRect q(sx < 0 ? 0 : splitX, sy < 0 ? 0 : splitY,
                          sx < 0 ? splitX : w - splitX, sy < 0 ? splitY : h - splitY);
            if (q.isEmpty())
                continue;
            GradientDef def;
            def.name = generateGradientName(shape->name());
            def.type = GradientDef::Linear;
            def.stops = stops;
            const QPointF local = c - QPointF(q.topLeft());
            def.p1x = qRound(local.x());
            def.p1y = qRound(local.y());
            def.p2x = qRound(local.x() + sx * k);
            def.p2y = qRound(local.y() + sy * k);
            exportedGradients.append(def);

            Element quadrant = fillChild(q, inset);
            quadrant.attributes.insert("style_bg_opa", "255");
            quadrant.attributes.insert("style_bg_grad", def.name);
            el->children.append(quadrant);
        }
    }
}

// Photoshop's Stripes interpolation gives each range between two stops one
// colour (psd-zoo fill/gradient_interp_stripes_five.psd: five stops, five
// stripes, one of them only one pixel wide). LVGL's 8 stops hold 4 stripes;
// with more, lvglCapGradientStops would turn hard edges into ramps. Along an
// axis-aligned line the stripes are rectangles: the sampled ramp is read at
// every integer pixel coordinate along the axis, as Photoshop samples it,
// and each run of one colour becomes a solid lv_obj child (inv-gradients
// fix 3). Before position 0 and after 1 the end colours pad.
QPsdExporterLvglPlugin::StripeRuns QPsdExporterLvglPlugin::stripeRuns(const QPsdShapeLayerItem *shape,
                                                                     const QPsdShapeLayerItem::FillGradient &fill,
                                                                     const QRect &box)
{
    StripeRuns runs;
    if (fill.lut.isEmpty() || fill.extent <= 0)
        return runs;
    const QPointF c = fill.center + QPointF(shape->rect().topLeft() - box.topLeft());
    const qreal a = qDegreesToRadians(fill.angle);
    // 0 degrees = left to right, 90 degrees = bottom to top
    runs.horizontal = std::abs(std::cos(a)) > 0.5;
    const qreal sign = runs.horizontal ? (std::cos(a) > 0 ? 1 : -1) : (std::sin(a) > 0 ? -1 : 1);
    const qreal centre = runs.horizontal ? c.x() : c.y();
    const int size = runs.horizontal ? box.width() : box.height();
    for (int p = 0; p < size; ++p) {
        // position t of coordinate p: p = centre + sign * (2t - 1) * extent
        const qreal t = qBound(0.0, ((p - centre) / (sign * fill.extent) + 1) / 2, 1.0);
        // A pixel exactly on a break takes the range above it: in
        // stripes_five (vertical, the ramp reversed) Photoshop's row 50 at
        // t = 0.75 has the colour of (0.75, 1), row 0 at t = 1 the last one
        const QRgb color = fill.lut.at(qBound<qsizetype>(0, qsizetype(std::ceil(t * (fill.lut.size() - 1) - 1e-6)), fill.lut.size() - 1));
        if (!runs.isEmpty() && runs.last().color == color)
            runs.last().to = p + 1;
        else
            runs.append({ p, p + 1, color });
    }
    return runs;
}

void QPsdExporterLvglPlugin::outputStripeBands(const StripeRuns &runs, const QRect &box, int inset, Element *el)
{
    prepareFillChildren(el, inset);
    for (const StripeRun &run : runs) {
        const QRect q = runs.horizontal ? QRect(run.from, 0, run.to - run.from, box.height())
                                        : QRect(0, run.from, box.width(), run.to - run.from);
        Element band = fillChild(q, inset);
        band.attributes.insert("style_bg_color", u"0x%1"_s.arg(run.color & 0xFFFFFF, 6, 16, QChar('0')));
        band.attributes.insert("style_bg_opa", QString::number(qAlpha(run.color)));
        el->children.append(band);
    }
}

bool QPsdExporterLvglPlugin::outputPatternFill(const QPsdShapeLayerItem *shape, const QRect &box, int inset,
                                               Element *el) const
{
    const auto child = patternTileChild({ shape->vscgPatternId(), shape->vscgPatternScale(), shape->vscgPatternAngle() },
                                        QRectF(box.adjusted(inset, inset, -inset, -inset)));
    if (!child)
        return false;
    prepareFillChildren(el, inset);
    el->children.append(*child);
    return true;
}

std::optional<QPsdExporterLvglPlugin::Element> QPsdExporterLvglPlugin::patternTileChild(const PatternTile &pattern,
                                                                                        const QRectF &content) const
{
    const QImage tile = model()->guiLayerTreeItemModel()->patternImage(pattern.id);
    // A tile too wide for LVGL is not written: the caller reports the pattern
    if (tile.isNull() || tile.width() <= 0 || tile.height() <= 0 || content.isEmpty()
        || tile.width() > lvglMaxImageWidth)
        return std::nullopt;
    const qreal scale = pattern.scale > 0 ? pattern.scale : 1;
    const qreal angle = pattern.angle;

    // The tile space (pixels of the tile) in the document: scaled, then
    // rotated counterclockwise by the angle, about the pattern's origin
    QTransform t;
    if (angle != 0)
        t.rotate(-angle);
    t.scale(scale, scale);
    const QRectF bounds = t.inverted().mapRect(content.translated(-pattern.origin));
    const int tw = tile.width();
    const int th = tile.height();
    const int bx = int(std::floor(bounds.left() / tw)) * tw;
    const int by = int(std::floor(bounds.top() / th)) * th;
    const int w = int(std::ceil(bounds.right())) - bx;
    const int h = int(std::ceil(bounds.bottom())) - by;
    if (w <= 0 || h <= 0 || qint64(w) * h > 64 * 1024 * 1024)
        return std::nullopt;

    imageStore = QPsdImageStore(dir, "images"_L1);
    // One file per pattern id, shared by every layer that uses the pattern
    const QString name = imageStore.save(imageFileName(u"pattern_%1"_s.arg(pattern.id), "PNG"_L1, pattern.id.toUtf8()),
                                         tile, "PNG");
    if (name.isEmpty())
        return std::nullopt;
    const QString imageName = QFileInfo(name).completeBaseName();
    const bool known = std::any_of(exportedImages.cbegin(), exportedImages.cend(),
                                   [&](const auto &pair) { return pair.first == imageName; });
    if (!known)
        exportedImages.append(qMakePair(imageName, name));

    Element child;
    child.type = "lv_obj";
    child.attributes.insert("x", QString::number(qRound(pattern.origin.x() + bx - content.x())));
    child.attributes.insert("y", QString::number(qRound(pattern.origin.y() + by - content.y())));
    child.attributes.insert("width", QString::number(w));
    child.attributes.insert("height", QString::number(h));
    child.attributes.insert("style_bg_opa", "0");
    child.attributes.insert("style_bg_image_src", imageName);
    child.attributes.insert("style_bg_image_tiled", "true");
    if (pattern.opacity < 1)
        child.attributes.insert("style_bg_image_opa", QString::number(qRound(pattern.opacity * 255)));
    child.attributes.insert("style_border_width", "0");
    child.attributes.insert("style_pad_all", "0");
    child.attributes.insert("style_radius", "0");
    child.attributes.insert("scrollbar_mode", "off");
    if (angle != 0 || scale != 1) {
        child.attributes.insert("style_transform_pivot_x", QString::number(-bx));
        child.attributes.insert("style_transform_pivot_y", QString::number(-by));
        if (angle != 0)
            child.attributes.insert("style_transform_rotation", QString::number(qRound(-angle * 10)));
        if (scale != 1) {
            const QString s = QString::number(qRound(scale * 256));
            child.attributes.insert("style_transform_scale_x", s);
            child.attributes.insert("style_transform_scale_y", s);
        }
    }
    return child;
}

// A stroke painted with a pattern, over a finished shape: a container with
// the shape and, on top of it, a plain lv_obj that holds the pattern's tiled
// child (patternTileChild) and is masked by the stroke (style_bitmap_mask_src).
// The mask is not exported: the generated code draws the stroke's coverage at
// run time with lv_draw_vector (LV_USE_VECTOR_GRAPHIC) into an A8 buffer. A
// centred stroke is the path stroked at its width; an inside or outside one is
// the path stroked at twice the width, then cut by the coverage of the
// path's own fill. The object is hidden until its mask is there, so that
// without vector drawing or memory the shape shows without its stroke instead
// of under a box of the pattern. The container takes the shape's id, opacity
// (for shape and stroke as a whole), visibility, blend mode and box shadow.
// Measured on the Photoshop composites of psd-zoo
// shape/stroke_pattern_angle.psd and effect/stroke_pattern_angle.psd.
bool QPsdExporterLvglPlugin::wrapPatternStroke(const PatternStroke &stroke, const QRect &box, Element *element) const
{
    if (stroke.path.isEmpty())
        return false;
    if (stroke.width <= 0)
        return true; // nothing to draw
    const bool centred = stroke.position == QPsdBorder::Center;
    const qreal width = centred ? stroke.width : 2 * stroke.width;

    QRect ringBox = box;
    if (ringBox.isEmpty()) {
        QPainterPathStroker stroker(stroke.pen);
        stroker.setDashPattern(Qt::SolidLine);
        stroker.setWidth(width);
        const QRectF bounds = stroke.position == QPsdBorder::Inner
                ? stroke.path.boundingRect() : stroker.createStroke(stroke.path).boundingRect();
        // Not for the rounding of an edge that lies on a pixel boundary
        ringBox = bounds.adjusted(0.01, 0.01, -0.01, -0.01).toAlignedRect();
    }
    auto tile = patternTileChild(stroke.tile, ringBox);
    if (!tile)
        return false;

    const auto plain = [this](const QRect &rect) {
        Element e;
        e.type = "lv_obj";
        outputRect(rect, &e);
        e.attributes.insert("style_bg_opa", "0");
        e.attributes.insert("style_border_width", "0");
        e.attributes.insert("style_pad_all", "0");
        e.attributes.insert("style_radius", "0");
        e.attributes.insert("scrollable", "false");
        e.attributes.insert("scrollbar_mode", "off");
        // What is added around a layer takes no clicks
        e.attributes.insert("clickable", "false");
        return e;
    };
    auto &attrs = element->attributes;
    const QRect shapeBox(attrs.value("x").toInt(), attrs.value("y").toInt(),
                         attrs.value("width").toInt(), attrs.value("height").toInt());
    const QRect bounds = ringBox.united(shapeBox);

    usesVector = true;
    Element ring = plain(ringBox.translated(-bounds.topLeft()));
    ring.note = u"pattern stroke"_s;
    ring.attributes.insert("hidden", "true");
    tile->attributes.insert("clickable", "false");
    ring.children.append(*tile);

    const int w = ringBox.width();
    const int h = ringBox.height();
    QStringList body;
    body << u"lv_obj_t * canvas = lv_canvas_create($obj);"_s;
    body << u"lv_canvas_set_draw_buf(canvas, buf);"_s;
    body << u"lv_vector_path_t * path = lv_vector_path_create(LV_VECTOR_PATH_QUALITY_HIGH);"_s;
    lvglAppendVectorPath(&body, u"pts"_s, stroke.path.translated(-ringBox.topLeft()));
    // The path drawn with paint; value is what its coverage src[4 * x + 3]
    // makes of the mask dst[x]
    const auto pass = [&](const QStringList &paint, const QString &value) {
        QStringList lines;
        lines << u"lv_canvas_fill_bg(canvas, lv_color_black(), LV_OPA_TRANSP);"_s;
        lines << u"lv_layer_t layer;"_s;
        lines << u"lv_canvas_init_layer(canvas, &layer);"_s;
        lines << u"lv_draw_vector_dsc_t * dsc = lv_draw_vector_dsc_create(&layer);"_s;
        lines << paint;
        lines << u"lv_draw_vector_dsc_add_path(dsc, path);"_s;
        lines << u"lv_draw_vector(dsc);"_s;
        lines << u"lv_draw_vector_dsc_delete(dsc);"_s;
        lines << u"lv_canvas_finish_layer(canvas, &layer);"_s;
        lines << u"for (int32_t y = 0; y < %1; y++) {"_s.arg(h);
        lines << u"    const uint8_t * src = buf->data + y * buf->header.stride;"_s;
        lines << u"    uint8_t * dst = mask->data + y * mask->header.stride;"_s;
        lines << u"    for (int32_t x = 0; x < %1; x++)"_s.arg(w);
        lines << u"        dst[x] = %1;"_s.arg(value);
        lines << u"}"_s;
        body << u"{"_s;
        for (const QString &line : std::as_const(lines))
            body << u"    "_s + line;
        body << u"}"_s;
    };
    QStringList line;
    line << u"lv_draw_vector_dsc_set_fill_opa(dsc, LV_OPA_TRANSP);"_s;
    line << u"lv_draw_vector_dsc_set_stroke_color(dsc, lv_color_white());"_s;
    line << u"lv_draw_vector_dsc_set_stroke_opa(dsc, LV_OPA_COVER);"_s;
    line << u"lv_draw_vector_dsc_set_stroke_width(dsc, %1);"_s.arg(lvglFloat(width));
    if (stroke.pen.capStyle() == Qt::RoundCap)
        line << u"lv_draw_vector_dsc_set_stroke_cap(dsc, LV_VECTOR_STROKE_CAP_ROUND);"_s;
    else if (stroke.pen.capStyle() == Qt::SquareCap)
        line << u"lv_draw_vector_dsc_set_stroke_cap(dsc, LV_VECTOR_STROKE_CAP_SQUARE);"_s;
    if (stroke.pen.joinStyle() == Qt::RoundJoin) {
        line << u"lv_draw_vector_dsc_set_stroke_join(dsc, LV_VECTOR_STROKE_JOIN_ROUND);"_s;
    } else if (stroke.pen.joinStyle() == Qt::BevelJoin) {
        line << u"lv_draw_vector_dsc_set_stroke_join(dsc, LV_VECTOR_STROKE_JOIN_BEVEL);"_s;
    } else {
        line << u"lv_draw_vector_dsc_set_stroke_miter_limit(dsc, %1);"_s
                    .arg(qBound(1, qRound(stroke.pen.miterLimit()), 65535));
    }
    pass(line, u"src[4 * x + 3]"_s);
    if (!centred) {
        QStringList fill;
        fill << u"lv_draw_vector_dsc_set_fill_color(dsc, lv_color_white());"_s;
        fill << u"lv_draw_vector_dsc_set_fill_opa(dsc, LV_OPA_COVER);"_s;
        if (stroke.path.fillRule() == Qt::OddEvenFill)
            fill << u"lv_draw_vector_dsc_set_fill_rule(dsc, LV_VECTOR_FILL_EVENODD);"_s;
        pass(fill, stroke.position == QPsdBorder::Inner
                           ? u"(uint8_t)(dst[x] * src[4 * x + 3] / 255)"_s
                           : u"(uint8_t)(dst[x] * (255 - src[4 * x + 3]) / 255)"_s);
    }
    body << u"lv_vector_path_delete(path);"_s;
    body << u"lv_obj_delete(canvas);"_s;
    body << u"lv_draw_buf_destroy(buf);"_s;
    body << u"lv_obj_set_style_bitmap_mask_src($obj, mask, 0);"_s;
    body << u"lv_obj_add_event_cb($obj, qpsd_canvas_delete_cb, LV_EVENT_DELETE, mask);"_s;
    body << u"lv_obj_remove_flag($obj, LV_OBJ_FLAG_HIDDEN);"_s;
    QStringList &out = ring.vector;
    out << u"lv_draw_buf_t * buf = lv_draw_buf_create(%1, %2, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);"_s.arg(w).arg(h);
    out << u"lv_draw_buf_t * mask = lv_draw_buf_create(%1, %2, LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO);"_s.arg(w).arg(h);
    out << u"if (buf != NULL && mask != NULL) {"_s;
    for (const QString &l : std::as_const(body))
        out << u"    "_s + l;
    out << u"} else {"_s;
    out << u"    if (buf != NULL)"_s;
    out << u"        lv_draw_buf_destroy(buf);"_s;
    out << u"    if (mask != NULL)"_s;
    out << u"        lv_draw_buf_destroy(mask);"_s;
    out << u"}"_s;

    Element wrapper = plain(bounds);
    wrapper.id = element->id;
    element->id.clear();
    for (const char *key : { "hidden", "blend_mode", "style_opa_layered", "style_shadow_width", "style_shadow_spread",
                             "style_shadow_offset_x", "style_shadow_offset_y", "style_shadow_color",
                             "style_shadow_opa" }) {
        if (attrs.contains(QLatin1StringView(key)))
            wrapper.attributes.insert(QLatin1StringView(key), attrs.take(QLatin1StringView(key)));
    }
    // The stroke overlaps the shape: both are composed in a layer first
    if (attrs.contains("style_opa"_L1))
        wrapper.attributes.insert("style_opa_layered", attrs.take("style_opa"_L1));
    attrs.insert("x", QString::number(shapeBox.x() - bounds.x()));
    attrs.insert("y", QString::number(shapeBox.y() - bounds.y()));
    wrapper.children.append(*element);
    wrapper.children.append(ring);
    *element = wrapper;
    return true;
}

void QPsdExporterLvglPlugin::prepareFillChildren(Element *el, int inset)
{
    el->attributes.insert("style_pad_all", "0");
    el->attributes.insert("scrollbar_mode", "off");
    if (inset > 0)
        el->attributes.insert("style_border_post", "true");
}

QPsdExporterLvglPlugin::Element QPsdExporterLvglPlugin::fillChild(const QRect &q, int inset)
{
    Element child;
    child.type = "lv_obj";
    const QRect r = q.translated(-inset, -inset);
    child.attributes.insert("x", QString::number(r.x()));
    child.attributes.insert("y", QString::number(r.y()));
    child.attributes.insert("width", QString::number(r.width()));
    child.attributes.insert("height", QString::number(r.height()));
    child.attributes.insert("style_border_width", "0");
    child.attributes.insert("style_pad_all", "0");
    child.attributes.insert("style_radius", "0");
    child.attributes.insert("scrollbar_mode", "off");
    return child;
}

QString QPsdExporterLvglPlugin::escapeCString(const QString &text)
{
    QString ret;
    for (const QChar &ch : text) {
        switch (ch.unicode()) {
        case '"': ret += "\\\""_L1; break;
        case '\\': ret += "\\\\"_L1; break;
        case '\n': ret += "\\n"_L1; break;
        case '\r': ret += "\\r"_L1; break;
        case '\t': ret += "\\t"_L1; break;
        default:
            ret += ch;
            break;
        }
    }
    return ret;
}

QString QPsdExporterLvglPlugin::fontExpression(const QString &fontValue)
{
    // "montserrat <size>" → &lv_font_montserrat_<n> with n rounded to the
    // nearest size LVGL actually ships (even numbers 8..48)
    const auto parts = fontValue.split(QChar(' '));
    // "ttf <variable>": a font loaded by TinyTTF (runFont, saveSource)
    if (parts.size() == 2 && parts.at(0) == "ttf"_L1)
        return parts.at(1);
    // "emoji <variable>": a color bitmap font (emojiFont)
    if (parts.size() == 2 && parts.at(0) == "emoji"_L1)
        return parts.at(1);
    // "shifted <variable>": a wrapped font (shiftedFont)
    if (parts.size() == 2 && parts.at(0) == "shifted"_L1)
        return parts.at(1);
    int size = 14;
    if (parts.size() == 2)
        size = parts.at(1).toInt();
    int rounded = qMin(montserratSize(size), maxMontserratSize);
    return u"&lv_font_montserrat_%1"_s.arg(rounded);
}

QPsdExporterLvglPlugin::FontMetrics QPsdExporterLvglPlugin::montserratMetrics(int size)
{
    // line_height and base_line of LVGL's (v9) lv_font_montserrat_<size>.c,
    // sizes 8, 10, .., 48
    static constexpr FontMetrics metrics[] = {
        { 10, 2 }, { 11, 2 }, { 15, 3 }, { 16, 3 }, { 18, 3 }, { 21, 4 }, { 22, 4 },
        { 24, 4 }, { 27, 5 }, { 29, 5 }, { 30, 5 }, { 33, 6 }, { 35, 6 }, { 38, 7 },
        { 40, 7 }, { 41, 7 }, { 44, 8 }, { 46, 8 }, { 49, 9 }, { 50, 9 }, { 52, 9 },
    };
    const int index = (qBound(8, size, maxMontserratSize) - 8) / 2;
    return metrics[index];
}

// line_height and base_line as lv_tiny_ttf_set_size() computes them (LVGL
// v9.4 lv_tiny_ttf.c): the em is scaled to the pixel size, in float, and the
// results are truncated. TinyTTF gives every glyph a box one pixel higher
// than its bitmap (box_h = y2 - y1 + 1), so LVGL draws the glyphs one pixel
// above the font's base line: the base line the glyphs really stand on is
// one more from the line's bottom (measured against the Photoshop composite
// of psd-zoo text/single_text_layer, large_font and tracking).
QPsdExporterLvglPlugin::FontMetrics QPsdExporterLvglPlugin::TtfFace::metrics(int pixelSize) const
{
    const float scale = static_cast<float>(pixelSize) / static_cast<float>(unitsPerEm);
    return { static_cast<int>(scale * static_cast<float>(ascent - descent + lineGap)),
             static_cast<int>(scale * static_cast<float>(lineGap - descent)) + 1 };
}

// The file fontconfig has for the font's family (the font database Qt
// resolved the family with on Linux), with the nearest weight and slant.
// Only a single-face TTF/OTF of exactly that family with glyph outlines
// counts: TinyTTF reads the first face of a file, no variable-font instances
// and no bitmap glyphs. Without fontconfig (fc-match) or without such a file
// the result is invalid.
QPsdExporterLvglPlugin::TtfFace QPsdExporterLvglPlugin::ttfFace(const QFont &font) const
{
    const QString family = font.family();
    const QString key = u"%1|%2|%3"_s.arg(family).arg(font.weight()).arg(font.italic());
    const auto cached = ttfFaces.constFind(key);
    if (cached != ttfFaces.constEnd())
        return *cached;
    TtfFace &face = ttfFaces[key];
    // QTPSD_LVGL_TTF_FONTS=0 keeps all text on the built-in Montserrat, as
    // on a host without the fonts (for output that must not depend on them)
    if (family.isEmpty() || qEnvironmentVariable("QTPSD_LVGL_TTF_FONTS") == "0"_L1)
        return face;

    // QFont weight (100..900) as fontconfig's (0..210)
    const int w = font.weight();
    const int fcWeight = w <= 100 ? 0 : w <= 200 ? 40 : w <= 300 ? 50 : w <= 400 ? 80 : w <= 500 ? 100
                         : w <= 600 ? 180 : w <= 700 ? 200 : w <= 800 ? 205 : 210;
    const int fcSlant = font.italic() ? 100 : 0;
    QString escaped = family;
    escaped.replace(u'\\', "\\\\"_L1).replace(u'-', "\\-"_L1).replace(u':', "\\:"_L1).replace(u',', "\\,"_L1);
    QProcess fc;
    fc.start("fc-match"_L1, { "-f"_L1, "%{file}\n%{family}\n%{weight}\n%{slant}\n%{index}\n%{variable}\n"_L1,
                              u"%1:weight=%2:slant=%3"_s.arg(escaped).arg(fcWeight).arg(fcSlant) });
    if (!fc.waitForFinished(5000) || fc.exitStatus() != QProcess::NormalExit || fc.exitCode() != 0)
        return face;
    const QStringList lines = QString::fromLocal8Bit(fc.readAllStandardOutput()).split(u'\n');
    if (lines.size() < 6)
        return face;
    const QFileInfo file(lines.at(0));
    const QString suffix = file.suffix().toLower();
    bool sameFamily = false;
    for (const QString &name : lines.at(1).split(u','))
        sameFamily = sameFamily || name.trimmed().compare(family, Qt::CaseInsensitive) == 0;
    if (!sameFamily || (suffix != "ttf"_L1 && suffix != "otf"_L1) || lines.at(4).toInt() != 0
        || lines.at(5).trimmed() == "True"_L1 || !file.isFile())
        return face;

    // hhea and head of the file, as stb_truetype reads them
    QFile f(file.absoluteFilePath());
    if (!f.open(QIODevice::ReadOnly))
        return face;
    const QByteArray directory = f.read(12);
    if (directory.size() < 12)
        return face;
    const int tables = qFromBigEndian<quint16>(directory.constData() + 4);
    const QByteArray records = f.read(16 * tables);
    QByteArray hhea, head, cblc;
    QByteArrayList tags;
    for (int i = 0; i + 1 <= records.size() / 16; ++i) {
        const char *record = records.constData() + 16 * i;
        const QByteArray tag(record, 4);
        tags.append(tag);
        if (tag != "hhea" && tag != "head" && tag != "CBLC")
            continue;
        if (!f.seek(qFromBigEndian<quint32>(record + 8)))
            return face;
        if (tag == "CBLC")
            cblc = f.read(8 + 48); // the header and the first strike's record
        else
            (tag == "hhea" ? hhea : head) = f.read(20);
    }
    // What stbtt_InitFont() needs: glyph outlines (TrueType or CFF), not
    // the bitmaps of a color emoji font
    const bool outlines = (tags.contains("glyf") && tags.contains("loca")) || tags.contains("CFF ");
    // Those are for FreeType (isColor), which LVGL lets select the first strike
    if (!outlines && tags.contains("CBDT") && tags.contains("cmap") && cblc.size() == 8 + 48
        && uchar(cblc.at(8 + 45)) > 0) {
        face.ascent = qint8(cblc.at(8 + 16));
        face.descent = qint8(cblc.at(8 + 17));
        face.strike = uchar(cblc.at(8 + 45)); // ppemY
        face.fileName = file.fileName();
        face.path = file.absoluteFilePath();
        return face;
    }
    if (!outlines || !tags.contains("cmap") || !tags.contains("hmtx") || hhea.size() < 10 || head.size() < 20)
        return face;
    const int unitsPerEm = qFromBigEndian<quint16>(head.constData() + 18);
    if (unitsPerEm <= 0)
        return face;
    face.ascent = qFromBigEndian<qint16>(hhea.constData() + 4);
    face.descent = qFromBigEndian<qint16>(hhea.constData() + 6);
    face.lineGap = qFromBigEndian<qint16>(hhea.constData() + 8);
    face.unitsPerEm = unitsPerEm;
    face.weightMatches = qAbs(lines.at(2).toDouble() - fcWeight) < 0.5;
    face.slantMatches = (lines.at(3).toDouble() > 0) == font.italic();
    face.fileName = file.fileName();
    face.path = file.absoluteFilePath();
    return face;
}

// The font file is copied to fonts/ of the export, next to images/: the
// generated code loads it from there ("A:fonts/", see saveHeader). A font
// file is not an image of the text; the text stays an lv_label or
// lv_spangroup.
QPsdExporterLvglPlugin::RunFont QPsdExporterLvglPlugin::runFont(const QPsdTextLayerItem::Run &run) const
{
    const int size = qRound(run.font.pointSizeF());
    const RunFont builtIn { u"montserrat %1"_s.arg(size), montserratMetrics(montserratSize(size)) };
    if (size <= 0)
        return builtIn;
    const TtfFace face = ttfFace(run.font);
    if (!face.isValid())
        return builtIn;
    for (const ExportedFont &font : std::as_const(exportedFonts)) {
        if (font.fileName == face.fileName && font.size == size)
            return { "ttf "_L1 + font.variable, face.metrics(size) };
    }
    const bool copied = std::any_of(exportedFonts.cbegin(), exportedFonts.cend(), [&](const ExportedFont &font) {
        return font.fileName == face.fileName;
    });
    if (!copied && !copyFontFile(face))
        return builtIn;
    // A C identifier of the file name and the size
    QString stem;
    for (const QChar c : QFileInfo(face.fileName).completeBaseName().toLower())
        stem += (c.unicode() < 128 && c.isLetterOrNumber()) ? c : QChar(u'_');
    QString variable = u"font_%1_%2"_s.arg(stem).arg(size);
    while (std::any_of(exportedFonts.cbegin(), exportedFonts.cend(), [&](const ExportedFont &font) {
               return font.variable == variable; }))
        variable += u'_';
    exportedFonts.append({ variable, face.fileName, size });
    return { "ttf "_L1 + variable, face.metrics(size) };
}

bool QPsdExporterLvglPlugin::copyFontFile(const TtfFace &face) const
{
    const QString target = dir.absoluteFilePath("fonts/"_L1 + face.fileName);
    QFile::remove(target);
    if (!dir.mkpath("fonts"_L1) || !QFile::copy(face.path, target)) {
        qWarning() << "lvgl exporter: cannot copy" << face.path << "to" << target;
        return false;
    }
    return true;
}

// Color emoji. TinyTTF draws outlines only; LVGL's FreeType driver
// (LV_USE_FREETYPE) has the color bitmaps of a CBDT font such as Noto Color
// Emoji, at the one size of its strike (109 px). The generated
// <base>_emoji_font() scales those to the run's size when they are drawn. The
// run is drawn with the built-in Montserrat (runFont) without FreeType, in the
// same layout.
// The glyphs bring their own colors, so a text whose drop shadow or color
// overlay is drawn with the text color keeps the built-in font, as does
// warped text, whose glyphs are placed one by one. "color emoji glyphs" is
// then reported (reportTextOmissions).
bool QPsdExporterLvglPlugin::emojiDrawn(const QPsdTextLayerItem *text, const QPsdTextLayerItem::Run &run) const
{
    if (qRound(run.font.pointSizeF()) <= 0 || run.text.trimmed().isEmpty() || !ttfFace(run.font).isColor()
        || text->isWarped()
        || !text->textPath().isEmpty() || text->orientation() != Qt::Horizontal || lvglNormalColorOverlay(text)
        || !lvglShadows(text, false, model()->guiLayerTreeItemModel()->globalLightAngle()).isEmpty())
        return false;
    const TtfFace face = ttfFace(run.font);
    if (!emojiFiles.contains(face.fileName) && copyFontFile(face))
        emojiFiles.insert(face.fileName);
    return emojiFiles.contains(face.fileName);
}

// The strike's ascent and descent at the run's size
QPsdExporterLvglPlugin::FontMetrics QPsdExporterLvglPlugin::emojiExtent(const QPsdTextLayerItem::Run &run) const
{
    const TtfFace face = ttfFace(run.font);
    const qreal scale = qreal(qRound(run.font.pointSizeF())) / face.strike;
    const int above = qCeil(face.ascent * scale);
    const int below = qCeil(-face.descent * scale);
    return { above + below, below };
}

QString QPsdExporterLvglPlugin::emojiFont(const QPsdTextLayerItem::Run &run, int up, const FontMetrics &metrics) const
{
    const TtfFace face = ttfFace(run.font);
    const int size = qRound(run.font.pointSizeF());
    for (const EmojiFont &font : std::as_const(emojiFonts)) {
        if (font.fileName == face.fileName && font.size == size && font.up == up
            && font.metrics.lineHeight == metrics.lineHeight && font.metrics.baseLine == metrics.baseLine)
            return "emoji "_L1 + font.variable;
    }
    QString variable = u"emoji_%1_%2"_s.arg(emojiFonts.size()).arg(size);
    emojiFonts.append({ variable, face.fileName, face.strike, size, up, metrics });
    return "emoji "_L1 + variable;
}

void QPsdExporterLvglPlugin::saveEmojiFontHelper(QTextStream &out, const QString &baseName) const
{
    QString code = QString::fromLatin1(R"(
#if LV_USE_FREETYPE
/* Color emoji: the bitmaps of a color font, which has them at one size
 * (`strike_px`), scaled to `size` px and drawn `up` px higher */
typedef struct {
    lv_font_t font;
    const lv_font_t * strike;
    int32_t strike_px;
    int32_t size;
    int32_t up;
} $n_emoji_font_t;

/* `v` px of the strike in px of the font, rounded down */
static int32_t $n_emoji_scale(const $n_emoji_font_t * emoji, int32_t v)
{
    const int32_t n = v * emoji->size;
    return n >= 0 ? n / emoji->strike_px : -((emoji->strike_px - 1 - n) / emoji->strike_px);
}

static bool $n_emoji_glyph_dsc(const lv_font_t * font, lv_font_glyph_dsc_t * dsc,
                               uint32_t letter, uint32_t letter_next)
{
    const $n_emoji_font_t * emoji = (const $n_emoji_font_t *)font;
    LV_UNUSED(letter_next);
    if (letter >= 0xFE00 && letter <= 0xFE0F) { /* variation selectors show nothing */
        lv_memzero(dsc, sizeof(*dsc));
        return true;
    }
    if (!emoji->strike->get_glyph_dsc(emoji->strike, dsc, letter, 0) || dsc->is_placeholder)
        return false; /* the fallback font has it */
    dsc->adv_w = (uint16_t)((dsc->adv_w * emoji->size + emoji->strike_px / 2) / emoji->strike_px);
    if (dsc->box_w == 0 || dsc->box_h == 0)
        return true;
    if (dsc->format != LV_FONT_GLYPH_FORMAT_IMAGE)
        return false;
    /* The px the scaled bitmap touches; y is up from the base line */
    const int32_t left = $n_emoji_scale(emoji, dsc->ofs_x);
    const int32_t right = -$n_emoji_scale(emoji, -(dsc->ofs_x + dsc->box_w));
    const int32_t bottom = $n_emoji_scale(emoji, dsc->ofs_y);
    const int32_t top = -$n_emoji_scale(emoji, -(dsc->ofs_y + dsc->box_h));
    dsc->ofs_x = (int16_t)left;
    dsc->box_w = (uint16_t)(right - left);
    dsc->ofs_y = (int16_t)(bottom + emoji->up);
    dsc->box_h = (uint16_t)(top - bottom);
    dsc->gid.index = letter; /* for $n_emoji_glyph_bitmap() */
    return true;
}

/* Each px is the mean of the strike's px it covers. FreeType's colors are
 * multiplied by their alpha, LVGL's ARGB8888 are not. */
static const void * $n_emoji_glyph_bitmap(lv_font_glyph_dsc_t * dsc, lv_draw_buf_t * draw_buf)
{
    const $n_emoji_font_t * emoji = (const $n_emoji_font_t *)dsc->resolved_font;
    const int32_t size = emoji->size;
    const int32_t px = emoji->strike_px;
    LV_UNUSED(draw_buf); /* none for images */
    lv_font_glyph_dsc_t glyph;
    lv_memzero(&glyph, sizeof(glyph));
    if (!emoji->strike->get_glyph_dsc(emoji->strike, &glyph, dsc->gid.index, 0))
        return NULL;
    glyph.resolved_font = emoji->strike;
    const lv_draw_buf_t * in = emoji->strike->get_glyph_bitmap(&glyph, NULL);
    if (in == NULL)
        return NULL;
    lv_draw_buf_t * out = NULL;
    if (in->header.cf == LV_COLOR_FORMAT_ARGB8888)
        out = lv_draw_buf_create(dsc->box_w, dsc->box_h, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
    if (out != NULL) {
        /* In 1/size px of the strike: a px of the strike is `size` wide, one of
         * the font `px`; (x0, y0) is the box's top left from the bitmap's */
        const int32_t in_w = in->header.w;
        const int32_t in_h = in->header.h;
        const int32_t x0 = $n_emoji_scale(emoji, glyph.ofs_x) * px - glyph.ofs_x * size;
        const int32_t y0 = (glyph.ofs_y + glyph.box_h) * size
                           + $n_emoji_scale(emoji, -(glyph.ofs_y + glyph.box_h)) * px;
        for (int32_t y = 0; y < dsc->box_h; ++y) {
            uint8_t * line = out->data + (uint32_t)y * out->header.stride;
            const int32_t y1 = y0 + y * px;
            for (int32_t x = 0; x < dsc->box_w; ++x) {
                const int32_t x1 = x0 + x * px;
                uint32_t sum[4] = { 0, 0, 0, 0 };
                for (int32_t sy = LV_MAX(y1, 0) / size; sy < in_h && sy * size < y1 + px; ++sy) {
                    const uint8_t * src = in->data + (uint32_t)sy * in->header.stride;
                    const int32_t h = LV_MIN((sy + 1) * size, y1 + px) - LV_MAX(sy * size, y1);
                    for (int32_t sx = LV_MAX(x1, 0) / size; sx < in_w && sx * size < x1 + px; ++sx) {
                        const int32_t w = LV_MIN((sx + 1) * size, x1 + px) - LV_MAX(sx * size, x1);
                        for (int32_t c = 0; c < 4; ++c)
                            sum[c] += (uint32_t)(w * h) * src[sx * 4 + c];
                    }
                }
                for (int32_t c = 0; c < 3; ++c)
                    line[x * 4 + c] = sum[3] == 0 ? 0 : (uint8_t)LV_MIN((sum[c] * 255U + sum[3] / 2) / sum[3], 255U);
                line[x * 4 + 3] = (uint8_t)((sum[3] + (uint32_t)(px * px) / 2) / (uint32_t)(px * px));
            }
        }
        lv_draw_buf_flush_cache(out, NULL);
    }
    if (emoji->strike->release_glyph != NULL && glyph.entry != NULL)
        emoji->strike->release_glyph(emoji->strike, &glyph);
    dsc->entry = (lv_cache_entry_t *)out; /* LVGL hands it to release_glyph */
    return out;
}

static void $n_emoji_release_glyph(const lv_font_t * font, lv_font_glyph_dsc_t * dsc)
{
    LV_UNUSED(font);
    lv_draw_buf_destroy((lv_draw_buf_t *)dsc->entry);
    dsc->entry = NULL;
}
#endif

/* The color font, or `fallback` without LV_USE_FREETYPE or when the file cannot
 * be read; either way with the given line, which holds the emoji */
static const lv_font_t * $n_emoji_font(const char * path, int32_t strike_px, int32_t size, int32_t up,
                                       int32_t line_height, int32_t base_line, const lv_font_t * fallback)
{
#if LV_USE_FREETYPE
    typedef $n_emoji_font_t emoji_font_t;
#else
    typedef struct { lv_font_t font; } emoji_font_t;
#endif
    emoji_font_t * emoji = (emoji_font_t *)lv_malloc_zeroed(sizeof(emoji_font_t));
    if (emoji == NULL)
        return fallback;
    emoji->font = *fallback;
    emoji->font.line_height = line_height;
    emoji->font.base_line = base_line;
#if LV_USE_FREETYPE
#if !LV_FREETYPE_USE_LVGL_PORT
    /* FreeType opens the file itself: no LVGL drive letter */
    if (path[0] != '\0' && path[1] == ':')
        path += 2;
#endif
    emoji->strike = lv_freetype_font_create(path, LV_FREETYPE_FONT_RENDER_MODE_BITMAP,
                                            (uint32_t)strike_px, LV_FREETYPE_FONT_STYLE_NORMAL);
    if (emoji->strike != NULL) {
        emoji->font.get_glyph_dsc = $n_emoji_glyph_dsc;
        emoji->font.get_glyph_bitmap = $n_emoji_glyph_bitmap;
        emoji->font.release_glyph = $n_emoji_release_glyph;
        emoji->font.static_bitmap = 0;
        emoji->font.fallback = fallback;
        emoji->strike_px = strike_px;
        emoji->size = size;
        emoji->up = up;
    }
#else
    LV_UNUSED(path);
    LV_UNUSED(strike_px);
    LV_UNUSED(size);
    LV_UNUSED(up);
#endif
    return &emoji->font;
}
)");
    out << code.replace("$n"_L1, baseName);
}

// LVGL draws a glyph where the font's glyph descriptor puts it and with the
// coverage of the font's bitmap, so what a style cannot say about the glyphs
// is said by a font that wraps the run's own (saveSource):
// - Photoshop's text gamma or, for anti-aliasing None, a threshold, as a
//   table for the coverage of a font file's glyphs (glyphTable)
// - faux italic: the rows of the bitmap moved sideways. Only for a font file
//   (TinyTTF has a bitmap of its own to read from); a built-in Montserrat is
//   written into the buffer LVGL draws from and stays upright, reported
// - baseline shift of a span, which LVGL lays out on one baseline with the
//   others of its line: the glyphs shift px higher
// - the strips beside a slanted span group (addSlantRoom): the glyphs moved
//   sideways
QString QPsdExporterLvglPlugin::shiftedFont(const QString &baseValue, int shift, bool slant, int table,
                                            int right) const
{
    slant = slant && baseValue.startsWith("ttf "_L1);
    if (shift == 0 && !slant && table < 0 && right == 0)
        return baseValue;
    for (const ShiftedFont &font : std::as_const(shiftedFonts)) {
        if (font.base == baseValue && font.shift == shift && font.slant == slant && font.table == table
            && font.right == right)
            return "shifted "_L1 + font.variable;
    }
    QString stem;
    for (const QChar c : fontExpression(baseValue))
        stem += (c.unicode() < 128 && c.isLetterOrNumber()) ? c : QChar(u'_');
    while (stem.startsWith(u'_'))
        stem.remove(0, 1);
    QString variable = "shifted_"_L1 + stem;
    if (shift != 0)
        variable += u"_%1%2"_s.arg(shift < 0 ? "down"_L1 : "up"_L1).arg(qAbs(shift));
    if (slant)
        variable += "_slant"_L1;
    if (table >= 0)
        variable += u"_ink%1"_s.arg(table);
    if (right != 0)
        variable += u"_%1%2"_s.arg(right < 0 ? "left"_L1 : "right"_L1).arg(qAbs(right));
    while (std::any_of(shiftedFonts.cbegin(), shiftedFonts.cend(), [&](const ShiftedFont &font) {
               return font.variable == variable; }))
        variable += u'_';
    shiftedFonts.append({ variable, baseValue, shift, slant, table, right });
    return "shifted "_L1 + variable;
}

QString QPsdExporterLvglPlugin::movedFont(const QString &fontValue, int right) const
{
    for (const ShiftedFont &font : std::as_const(shiftedFonts)) {
        if (fontValue == "shifted "_L1 + font.variable) {
            const ShiftedFont f = font; // shiftedFont appends to the list
            return shiftedFont(f.base, f.shift, f.slant, f.table, f.right + right);
        }
    }
    return shiftedFont(fontValue, 0, false, -1, right);
}

QString QPsdExporterLvglPlugin::shadowFont(const QString &fontValue) const
{
    for (const ShiftedFont &font : std::as_const(shiftedFonts)) {
        if (fontValue != "shifted "_L1 + font.variable)
            continue;
        if (font.table < 0 || glyphTables.at(font.table).threshold)
            return fontValue;
        const ShiftedFont f = font; // shiftedFont appends to the list
        return shiftedFont(f.base, f.shift, f.slant, -1, f.right);
    }
    return fontValue;
}

// The table is for glyphs that otherwise have Photoshop's ink. It is left out,
// measured on the Photoshop composites of psd-zoo, for
// - the built-in Montserrat, whose glyphs are not Photoshop's: 12 of the 67
//   text/ files lose more than 0.1 points by it (align_center 90.73 to 90.16)
// - warped text, whose glyphs LVGL turns and scales one by one: that alone
//   leaves it with 2 to 40 % less ink than Photoshop's (text_warp/fish 94.29,
//   92.42 with the table)
// - large glyphs, whose edges hardly count: LVGL's ink is 7 % over
//   Photoshop's at 36 px, 3 % at 72 px and 2.5 % at 100 px, where the table
//   removes it, but 1 % under it at 200 px (document/resolution_600dpi 99.72,
//   99.55 with the table). No file has a size in between.
int QPsdExporterLvglPlugin::glyphTable(const QPsdTextLayerItem *text, const QPsdTextLayerItem::Run &run,
                                       const RunFont &font, const QColor &color,
                                       const std::optional<QColor> &backdrop) const
{
    constexpr qreal largestGammaSize = 150;
    if (!font.value.startsWith("ttf "_L1) || text->isWarped())
        return -1;
    GlyphTable table;
    if (text->antiAliasMethod() == QPsdTextLayerItem::AntiAliasMethod::None) {
        table.values = QByteArray(128, '\0') + QByteArray(128, '\xff');
        table.note = u"anti-aliasing None"_s;
        table.threshold = true;
    } else if (run.font.pointSizeF() > largestGammaSize) {
        return -1;
    } else {
        // An unknown backdrop is taken as the one the text is readable on
        const QColor b = backdrop.value_or(qGray(color.rgb()) < 128 ? QColor(Qt::white) : QColor(Qt::black));
        if ((b.rgb() & 0xFFFFFF) == (color.rgb() & 0xFFFFFF))
            return -1;
        table.values = lvglTextGammaTable(color, b);
        table.note = u"Photoshop's text gamma for 0x%1 on 0x%2"_s
                         .arg(color.rgb() & 0xFFFFFF, 6, 16, QChar('0')).arg(b.rgb() & 0xFFFFFF, 6, 16, QChar('0'));
    }
    for (qsizetype i = 0; i < glyphTables.size(); ++i) {
        if (glyphTables.at(i).values == table.values)
            return int(i);
    }
    glyphTables.append(table);
    return int(glyphTables.size()) - 1;
}

std::optional<QColor> QPsdExporterLvglPlugin::flatBackdrop(const QModelIndex &textIndex) const
{
    const auto *text = static_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));
    const QImage backdrop = backdropComposite(textIndex, computeTextBounds(text) & QRect(QPoint(0, 0), canvasSize()));
    if (backdrop.isNull())
        return std::nullopt;
    const QRgb color = backdrop.pixel(0, 0);
    for (int y = 0; y < backdrop.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(backdrop.constScanLine(y));
        if (std::any_of(line, line + backdrop.width(), [&](QRgb p) { return p != color; }))
            return std::nullopt;
    }
    return QColor(color);
}

QString QPsdExporterLvglPlugin::imageSourcePath(const QString &imageName) const
{
    for (const auto &pair : exportedImages) {
        if (pair.first == imageName)
            return u"A:images/%1"_s.arg(pair.second);
    }
    return u"A:images/%1.png"_s.arg(imageName);
}

void QPsdExporterLvglPlugin::emitGradient(QTextStream &out, const GradientDef &grad) const
{
    const QString n = grad.name;
    // lv_grad_init_stops() takes at most LV_GRADIENT_MAX_STOPS (8 by default)
    // stops and hangs on more: every emitted gradient is capped here
    const QList<GradientStop> stops = lvglCapGradientStops(grad.stops);
    const char *extend = grad.reflect ? "LV_GRAD_EXTEND_REFLECT" : "LV_GRAD_EXTEND_PAD";
    out << "    static lv_grad_dsc_t grad_" << n << ";\n";
    out << "    {\n";
    out << "        static const lv_color_t stops_" << n << "_colors[] = {";
    for (const auto &stop : stops)
        out << " LV_COLOR_MAKE(0x" << QString::number((stop.rgb >> 16) & 0xFF, 16)
            << ", 0x" << QString::number((stop.rgb >> 8) & 0xFF, 16)
            << ", 0x" << QString::number(stop.rgb & 0xFF, 16) << "),";
    out << " };\n";
    out << "        static const lv_opa_t stops_" << n << "_opa[] = {";
    for (const auto &stop : stops)
        out << " " << stop.opa << ",";
    out << " };\n";
    out << "        static const uint8_t stops_" << n << "_fracs[] = {";
    for (const auto &stop : stops)
        out << " " << stop.offset << ",";
    out << " };\n";
    switch (grad.type) {
    case GradientDef::Linear:
        out << "        lv_grad_linear_init(&grad_" << n << ", " << grad.p1x << ", " << grad.p1y
            << ", " << grad.p2x << ", " << grad.p2y << ", " << extend << ");\n";
        break;
    case GradientDef::Radial:
        out << "        lv_grad_radial_init(&grad_" << n << ", " << grad.p1x << ", " << grad.p1y
            << ", " << grad.p2x << ", " << grad.p2y << ", " << extend << ");\n";
        break;
    case GradientDef::Conical:
        out << "        lv_grad_conical_init(&grad_" << n << ", " << grad.p1x << ", " << grad.p1y
            << ", " << grad.p2x << ", " << grad.p2y << ", " << extend << ");\n";
        break;
    }
    out << "        lv_grad_init_stops(&grad_" << n << ", stops_" << n << "_colors, stops_" << n
        << "_opa, stops_" << n << "_fracs, " << stops.size() << ");\n";
    out << "    }\n";
}

void QPsdExporterLvglPlugin::emitElement(QTextStream &out, const Element &element, const QString &parentVar,
                                         int indent, int *counter, const QSet<QString> &exportIds) const
{
    const QString pad(indent * 4, QChar(' '));
    QString var = u"obj_%1"_s.arg((*counter)++);

    QString createFunc = "lv_obj_create"_L1;
    if (element.type == "lv_label"_L1)
        createFunc = "lv_label_create"_L1;
    else if (element.type == "lv_image"_L1)
        createFunc = "lv_image_create"_L1;
    else if (element.type == "lv_button"_L1)
        createFunc = "lv_button_create"_L1;
    else if (element.type == "lv_spangroup"_L1)
        createFunc = "lv_spangroup_create"_L1;

    out << pad << "{\n";
    const QString ipad = pad + "    "_L1;
    if (!element.note.isEmpty())
        out << ipad << "/* " << element.note << " */\n";
    // A vector-drawn path (outputVectorPath) is an lv_canvas when LVGL has
    // vector drawing, else a plain lv_obj with the fallback styles
    const bool isVector = element.type == "lv_canvas"_L1;
    if (isVector) {
        out << "#if LV_USE_VECTOR_GRAPHIC && LV_USE_CANVAS\n";
        out << ipad << "lv_obj_t * " << var << " = lv_canvas_create(" << parentVar << ");\n";
        out << "#else\n";
        out << ipad << "lv_obj_t * " << var << " = lv_obj_create(" << parentVar << ");\n";
        for (auto it = element.fallback.constBegin(); it != element.fallback.constEnd(); ++it) {
            const QString &key = it.key();
            QString value = it.value();
            if (key.endsWith("_color"_L1))
                value = u"lv_color_hex(%1)"_s.arg(value);
            else if (key == "style_bg_grad"_L1)
                value.prepend("&grad_"_L1);
            out << ipad << "lv_obj_set_" << key << "(" << var << ", " << value << ", 0);\n";
        }
        out << "#endif\n";
    } else {
        out << ipad << "lv_obj_t * " << var << " = " << createFunc << "(" << parentVar << ");\n";
    }
    if (!element.id.isEmpty() && exportIds.contains(element.id))
        out << ipad << "s_" << element.id << " = " << var << ";\n";

    // Position and size first
    const auto &attrs = element.attributes;
    if (attrs.contains("x"_L1) && attrs.contains("y"_L1))
        out << ipad << "lv_obj_set_pos(" << var << ", " << attrs.value("x"_L1) << ", " << attrs.value("y"_L1) << ");\n";
    if (attrs.contains("width"_L1) && attrs.contains("height"_L1))
        out << ipad << "lv_obj_set_size(" << var << ", " << attrs.value("width"_L1) << ", " << attrs.value("height"_L1) << ");\n";

    for (auto it = attrs.constBegin(); it != attrs.constEnd(); ++it) {
        const QString &key = it.key();
        const QString &value = it.value();
        if (key == "x"_L1 || key == "y"_L1 || key == "width"_L1 || key == "height"_L1 || key == "warp_text"_L1
            || key == "warp_mesh"_L1 || key == "warp_mesh_font"_L1 || key == "warp_mesh_points"_L1
            || key == "place_marker"_L1)
            continue;
        if (key == "hidden"_L1) {
            if (value == "true"_L1)
                out << ipad << "lv_obj_add_flag(" << var << ", LV_OBJ_FLAG_HIDDEN);\n";
        } else if (key == "blend_mode"_L1) {
            out << ipad << "lv_obj_set_style_blend_mode(" << var << ", " << value << ", 0);\n";
        } else if (key == "dissolve_mask"_L1) {
            out << ipad << sourceBaseName << "_dissolve(" << var << ", " << value << ");\n";
        } else if (key == "satin_mask"_L1) {
            // Below, once the styles it reads are set
        } else if (key == "scrollbar_mode"_L1) {
            if (value == "off"_L1)
                out << ipad << "lv_obj_set_scrollbar_mode(" << var << ", LV_SCROLLBAR_MODE_OFF);\n";
        } else if (key == "style_clip_corner"_L1) {
            out << ipad << "lv_obj_set_style_clip_corner(" << var << ", " << value << ", 0);\n";
        } else if (key == "scrollable"_L1) {
            if (value == "false"_L1)
                out << ipad << "lv_obj_remove_flag(" << var << ", LV_OBJ_FLAG_SCROLLABLE);\n";
        } else if (key == "clickable"_L1) {
            if (value == "false"_L1)
                out << ipad << "lv_obj_remove_flag(" << var << ", LV_OBJ_FLAG_CLICKABLE);\n";
        } else if (key == "style_pad_all"_L1) {
            out << ipad << "lv_obj_set_style_pad_all(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_pad_top"_L1) {
            out << ipad << "lv_obj_set_style_pad_top(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_pad_bottom"_L1) {
            out << ipad << "lv_obj_set_style_pad_bottom(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_opa"_L1) {
            out << ipad << "lv_obj_set_style_opa(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_opa_layered"_L1) {
            out << ipad << "lv_obj_set_style_opa_layered(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_bg_color"_L1) {
            out << ipad << "lv_obj_set_style_bg_color(" << var << ", lv_color_hex(" << value << "), 0);\n";
        } else if (key == "style_bg_opa"_L1) {
            out << ipad << "lv_obj_set_style_bg_opa(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_bg_grad"_L1) {
            out << ipad << "lv_obj_set_style_bg_grad(" << var << ", &grad_" << value << ", 0);\n";
        } else if (key == "style_radius"_L1) {
            out << ipad << "lv_obj_set_style_radius(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_clip_corner"_L1) {
            out << ipad << "lv_obj_set_style_clip_corner(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_border_post"_L1) {
            out << ipad << "lv_obj_set_style_border_post(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_border_width"_L1) {
            out << ipad << "lv_obj_set_style_border_width(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_border_color"_L1) {
            out << ipad << "lv_obj_set_style_border_color(" << var << ", lv_color_hex(" << value << "), 0);\n";
        } else if (key == "style_border_opa"_L1) {
            out << ipad << "lv_obj_set_style_border_opa(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_shadow_width"_L1) {
            out << ipad << "lv_obj_set_style_shadow_width(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_shadow_color"_L1) {
            out << ipad << "lv_obj_set_style_shadow_color(" << var << ", lv_color_hex(" << value << "), 0);\n";
        } else if (key == "style_shadow_opa"_L1) {
            out << ipad << "lv_obj_set_style_shadow_opa(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_shadow_offset_x"_L1) {
            out << ipad << "lv_obj_set_style_shadow_offset_x(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_shadow_offset_y"_L1) {
            out << ipad << "lv_obj_set_style_shadow_offset_y(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_shadow_spread"_L1) {
            out << ipad << "lv_obj_set_style_shadow_spread(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_outline_width"_L1) {
            out << ipad << "lv_obj_set_style_outline_width(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_outline_pad"_L1) {
            out << ipad << "lv_obj_set_style_outline_pad(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_outline_color"_L1) {
            out << ipad << "lv_obj_set_style_outline_color(" << var << ", lv_color_hex(" << value << "), 0);\n";
        } else if (key == "style_outline_opa"_L1) {
            out << ipad << "lv_obj_set_style_outline_opa(" << var << ", " << value << ", 0);\n";
        } else if (key == "text"_L1) {
            out << ipad << "lv_label_set_text(" << var << ", \"" << escapeCString(value) << "\");\n";
        } else if (key == "long_mode"_L1) {
            out << ipad << "lv_label_set_long_mode(" << var << ", " << value << ");\n";
        } else if (key == "style_text_color"_L1) {
            out << ipad << "lv_obj_set_style_text_color(" << var << ", lv_color_hex(" << value << "), 0);\n";
        } else if (key == "style_text_font"_L1) {
            out << ipad << "lv_obj_set_style_text_font(" << var << ", " << fontExpression(value) << ", 0);\n";
        } else if (key == "style_text_opa"_L1) {
            out << ipad << "lv_obj_set_style_text_opa(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_text_decor"_L1) {
            out << ipad << "lv_obj_set_style_text_decor(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_bg_image_src"_L1) {
            out << ipad << "lv_obj_set_style_bg_image_src(" << var << ", \"" << imageSourcePath(value) << "\", 0);\n";
        } else if (key == "style_bg_image_opa"_L1) {
            out << ipad << "lv_obj_set_style_bg_image_opa(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_bg_image_tiled"_L1) {
            out << ipad << "lv_obj_set_style_bg_image_tiled(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_image_recolor"_L1) {
            out << ipad << "lv_obj_set_style_image_recolor(" << var << ", lv_color_hex(" << value << "), 0);\n";
        } else if (key == "style_image_recolor_opa"_L1) {
            out << ipad << "lv_obj_set_style_image_recolor_opa(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_text_letter_space"_L1) {
            out << ipad << "lv_obj_set_style_text_letter_space(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_text_line_space"_L1) {
            out << ipad << "lv_obj_set_style_text_line_space(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_text_align"_L1) {
            QString align;
            if (value == "left"_L1)
                align = "LV_TEXT_ALIGN_LEFT"_L1;
            else if (value == "right"_L1)
                align = "LV_TEXT_ALIGN_RIGHT"_L1;
            else if (value == "center"_L1)
                align = "LV_TEXT_ALIGN_CENTER"_L1;
            if (!align.isEmpty())
                out << ipad << "lv_obj_set_style_text_align(" << var << ", " << align << ", 0);\n";
        } else if (key == "style_transform_rotation"_L1) {
            out << ipad << "lv_obj_set_style_transform_rotation(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_transform_scale_x"_L1) {
            out << ipad << "lv_obj_set_style_transform_scale_x(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_transform_scale_y"_L1) {
            out << ipad << "lv_obj_set_style_transform_scale_y(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_transform_pivot_x"_L1) {
            out << ipad << "lv_obj_set_style_transform_pivot_x(" << var << ", " << value << ", 0);\n";
        } else if (key == "style_transform_pivot_y"_L1) {
            out << ipad << "lv_obj_set_style_transform_pivot_y(" << var << ", " << value << ", 0);\n";
        } else if (key == "image_pivot"_L1) {
            out << ipad << "lv_image_set_pivot(" << var << ", " << value << ");\n";
        } else if (key == "image_rotation"_L1) {
            out << ipad << "lv_image_set_rotation(" << var << ", " << value << ");\n";
        } else if (key == "image_scale_x"_L1) {
            out << ipad << "lv_image_set_scale_x(" << var << ", " << value << ");\n";
        } else if (key == "image_scale_y"_L1) {
            out << ipad << "lv_image_set_scale_y(" << var << ", " << value << ");\n";
        } else if (key == "src"_L1) {
            out << ipad << "lv_image_set_src(" << var << ", \"" << imageSourcePath(value) << "\");\n";
        } else if (key == "style_bitmap_mask_src"_L1) {
            out << ipad << "lv_obj_set_style_bitmap_mask_src(" << var << ", &" << value << ", 0);\n";
        } else {
            qWarning() << "lvgl exporter: unhandled attribute" << key << "=" << value;
        }
    }

    // Warped text (outputText): the label's glyphs along the warp, once its
    // text and text styles are set
    // With the font file, through the warp itself (<base>_warp_mesh)
    if (attrs.contains("warp_mesh"_L1)) {
        out << ipad << "{\n";
        out << ipad << "    /* The control points of the warp, from the label's top left */\n";
        out << ipad << "    static const float warp[32] = { " << attrs.value("warp_mesh_points"_L1) << " };\n";
        out << ipad << "    if (!" << sourceBaseName << "_warp_mesh(" << var << ", " << sourceBaseName.toUpper()
            << "_FONT_DIR \"" << escapeCString(attrs.value("warp_mesh_font"_L1)) << "\", "
            << attrs.value("warp_mesh"_L1) << "))\n";
        out << ipad << "        " << sourceBaseName << "_warp_text(" << var << ", " << attrs.value("warp_text"_L1) << ");\n";
        out << ipad << "}\n";
    } else if (attrs.contains("warp_text"_L1)) {
        out << ipad << sourceBaseName << "_warp_text(" << var << ", " << attrs.value("warp_text"_L1) << ");\n";
    }

    // The marker of a list item in wrapped or centered text (outputTextParts)
    if (attrs.contains("place_marker"_L1))
        out << ipad << sourceBaseName << "_place_marker(" << var << ", " << attrs.value("place_marker"_L1) << ");\n";

    // The mask of a satin (outputInnerEffects)
    if (attrs.contains("satin_mask"_L1))
        out << ipad << sourceBaseName << "_satin(" << var << ", " << attrs.value("satin_mask"_L1) << ");\n";

    // The draw lines of a vector path, or of a vector mask (outputNativeMasks)
    if (!element.vector.isEmpty()) {
        out << "#if LV_USE_VECTOR_GRAPHIC && LV_USE_CANVAS\n";
        out << ipad << "{\n";
        for (QString line : element.vector)
            out << ipad << "    " << line.replace("$obj"_L1, var) << "\n";
        out << ipad << "}\n";
        out << "#endif\n";
    }

    bool hasSpans = false;
    for (const Element &child : element.children) {
        if (child.type == "lv_span"_L1) {
            // One styled span of an lv_spangroup (outputTextSpans)
            hasSpans = true;
            const auto &sa = child.attributes;
            const QString spad = ipad + "    "_L1;
            out << ipad << "{\n";
            out << spad << "lv_span_t * span = lv_spangroup_add_span(" << var << ");\n";
            out << spad << "lv_span_set_text(span, \"" << escapeCString(sa.value("text"_L1)) << "\");\n";
            out << spad << "lv_style_t * span_style = lv_span_get_style(span);\n";
            if (sa.contains("style_text_color"_L1))
                out << spad << "lv_style_set_text_color(span_style, lv_color_hex(" << sa.value("style_text_color"_L1) << "));\n";
            if (sa.contains("style_text_font"_L1))
                out << spad << "lv_style_set_text_font(span_style, " << fontExpression(sa.value("style_text_font"_L1)) << ");\n";
            if (sa.contains("style_text_letter_space"_L1))
                out << spad << "lv_style_set_text_letter_space(span_style, " << sa.value("style_text_letter_space"_L1) << ");\n";
            if (sa.contains("style_text_decor"_L1))
                out << spad << "lv_style_set_text_decor(span_style, " << sa.value("style_text_decor"_L1) << ");\n";
            if (sa.contains("style_text_opa"_L1))
                out << spad << "lv_style_set_text_opa(span_style, " << sa.value("style_text_opa"_L1) << ");\n";
            out << ipad << "}\n";
            continue;
        }
        emitElement(out, child, var, indent + 1, counter, exportIds);
    }
    if (hasSpans)
        out << ipad << "lv_spangroup_refresh(" << var << ");\n";

    out << pad << "}\n";
}

bool QPsdExporterLvglPlugin::saveHeader(const QString &baseName, const ExportData &exports) const
{
    QFile file(dir.absoluteFilePath(baseName + ".h"_L1));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;

    QTextStream out(&file);
    const QString guard = baseName.toUpper() + "_H"_L1;
    out << "/* Generated by Qt PSD Exporter - LVGL C exporter */\n";
    out << "#ifndef " << guard << "\n";
    out << "#define " << guard << "\n\n";
    out << "#include \"lvgl.h\"\n\n";
    if (usesSpans) {
        // LVGL options beyond the default lv_conf.h that the output needs
        out << "/* Needs LV_USE_SPAN 1 in lv_conf.h: text with mixed run styles is an\n";
        out << " * lv_spangroup. */\n";
        out << "#if !LV_USE_SPAN\n";
        out << "#error \"" << baseName << " needs LV_USE_SPAN 1 in lv_conf.h (lv_spangroup)\"\n";
        out << "#endif\n\n";
    }
    if (!exportedFonts.isEmpty()) {
        const QString macro = baseName.toUpper() + "_FONT_DIR"_L1;
        QStringList files;
        for (const ExportedFont &font : std::as_const(exportedFonts)) {
            if (!files.contains(font.fileName))
                files.append(font.fileName);
        }
        out << "/* Text is drawn with its own font files, loaded by LVGL's TinyTTF at the\n";
        out << " * exact pixel size. Needs in lv_conf.h:\n";
        out << " *   LV_USE_TINY_TTF 1\n";
        out << " *   LV_TINY_TTF_FILE_SUPPORT 1  (with a file system driver, as for the images)\n";
        out << " * The files are in fonts/ of this export and are read from " << macro << ":\n";
        for (const QString &name : std::as_const(files))
            out << " *   " << name << "\n";
        out << " * Without TinyTTF, or when a file cannot be read, that text is drawn with the\n";
        out << " * built-in Montserrat of the nearest size (LV_FONT_MONTSERRAT_<n>); its\n";
        out << " * position and line pitch stay those computed for the font file. */\n";
        out << "#ifndef " << macro << "\n";
        out << "#define " << macro << " \"A:fonts/\"\n";
        out << "#endif\n\n";
    }
    if (!emojiFonts.isEmpty()) {
        const QString macro = baseName.toUpper() + "_FONT_DIR"_L1;
        QStringList files;
        for (const EmojiFont &font : std::as_const(emojiFonts)) {
            if (!files.contains(font.fileName))
                files.append(font.fileName);
        }
        out << "/* Color emoji are drawn from a color bitmap font by LVGL's FreeType driver.\n";
        out << " * Needs in lv_conf.h:\n";
        out << " *   LV_USE_FREETYPE 1  (with the FreeType library, built with PNG support)\n";
        out << " * The files are in fonts/ of this export and are read from " << macro << "\n";
        out << " * (without the drive letter, unless LV_FREETYPE_USE_LVGL_PORT is 1):\n";
        for (const QString &name : std::as_const(files))
            out << " *   " << name << "\n";
        out << " * Without FreeType, or when a file cannot be read, the emoji are missing glyphs\n";
        out << " * of the built-in Montserrat. */\n";
        out << "#ifndef " << macro << "\n";
        out << "#define " << macro << " \"A:fonts/\"\n";
        out << "#endif\n\n";
    }
    if (usesVector) {
        out << "/* Shape layers with a custom path or an ellipse are drawn at run time with\n";
        out << " * lv_draw_vector on an lv_canvas (an ARGB8888 draw buffer of the layer's\n";
        out << " * size). That needs in lv_conf.h:\n";
        out << " *   LV_USE_VECTOR_GRAPHIC 1, LV_USE_CANVAS 1, LV_USE_MATRIX 1, LV_USE_FLOAT 1\n";
        out << " *   and a vector renderer such as LV_USE_THORVG_INTERNAL 1 (C++: link the\n";
        out << " *   C++ runtime).\n";
        out << " * Without LV_USE_VECTOR_GRAPHIC and LV_USE_CANVAS these shapes are not drawn:\n";
        out << " * an empty object stands at the layer's place (for an ellipse, an object\n";
        out << " * with a radius). */\n\n";
    }
    out << "#ifdef __cplusplus\n";
    out << "extern \"C\" {\n";
    out << "#endif\n\n";
    out << "extern const int32_t " << baseName << "_width;\n";
    out << "extern const int32_t " << baseName << "_height;\n\n";
    out << "/* Create the screen contents as a child of `parent`.\n";
    out << " * Image assets are loaded from \"A:images/\"; register an LVGL\n";
    out << " * filesystem driver for the 'A' drive letter accordingly. */\n";
    out << "lv_obj_t * " << baseName << "_create(lv_obj_t * parent);\n";
    for (const auto &exp : exports) {
        out << "\nvoid " << baseName << "_set_" << exp.first << "_visible(bool visible);\n";
    }
    out << "\n#ifdef __cplusplus\n";
    out << "} /* extern \"C\" */\n";
    out << "#endif\n\n";
    out << "#endif /* " << guard << " */\n";
    return true;
}

bool QPsdExporterLvglPlugin::saveSource(const QString &baseName, const Element &root, const ExportData &exports, const QSize &targetSize) const
{
    QFile file(dir.absoluteFilePath(baseName + ".c"_L1));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;

    QSet<QString> exportIds;
    for (const auto &exp : exports)
        exportIds.insert(exp.first);

    sourceBaseName = baseName;
    QTextStream out(&file);
    out << "/* Generated by Qt PSD Exporter - LVGL C exporter */\n";
    out << "#include \"" << baseName << ".h\"\n";
    // Warped text walks its UTF-8 with lv_text_encoded_next (LVGL's
    // private text API) and places the glyphs with float math
    if (usesWarpText)
        out << "#include \"lvgl_private.h\"\n#include <math.h>\n";
    out << "\n";
    out << "const int32_t " << baseName << "_width = " << targetSize.width() << ";\n";
    out << "const int32_t " << baseName << "_height = " << targetSize.height() << ";\n";

    for (const QString &id : std::as_const(exportIds))
        out << "\nstatic lv_obj_t * s_" << id << ";\n";

    if (!exportedFonts.isEmpty()) {
        // The font file at the pixel size, or the built-in fallback
        out << "\nstatic const lv_font_t * " << baseName << "_font(const char * path, int32_t size, const lv_font_t * fallback)\n";
        out << "{\n";
        out << "#if LV_USE_TINY_TTF && LV_TINY_TTF_FILE_SUPPORT\n";
        out << "    const lv_font_t * font = lv_tiny_ttf_create_file(path, size);\n";
        out << "    if (font != NULL) return font;\n";
        out << "#else\n";
        out << "    LV_UNUSED(path);\n";
        out << "    LV_UNUSED(size);\n";
        out << "#endif\n";
        out << "    return fallback;\n";
        out << "}\n";
    }
    if (!emojiFonts.isEmpty())
        saveEmojiFontHelper(out, baseName);
    for (qsizetype i = 0; i < glyphTables.size(); ++i) {
        const GlyphTable &table = glyphTables.at(i);
        out << "\n/* Glyph coverage: " << table.note << " */\n";
        out << "static const uint8_t " << baseName << "_ink" << i << "[256] = {";
        for (int c = 0; c < table.values.size(); ++c)
            out << (c % 16 == 0 ? "\n    "_L1 : " "_L1) << int(uchar(table.values.at(c))) << ",";
        out << "\n};\n";
    }
    if (!shiftedFonts.isEmpty()) {
        const QString n = baseName;
        out << R"(
/* A font that draws the glyphs of `base` as Photoshop does: their coverage
 * through the table `ink` (NULL: as it is), slanted (faux italic), `shift` px
 * above the base line (baseline shift) and `right` px to the right */
typedef struct {
    lv_font_t font;
    const lv_font_t * base;
    const uint8_t * ink;
    bool slant;
    int32_t shift;
    int32_t right;
} )" << n << R"(_shifted_font_t;

/* How far the slant moves row `row` of a glyph to the right, in 1/256 px: 0.17633
 * (10 degrees) of the height of the row's middle above the base line. The glyph
 * bitmaps of TinyTTF have an empty row at the bottom that ofs_y does not count. */
static int32_t )" << n << R"(_slant(int32_t ofs_y, int32_t box_h, int32_t row)
{
    return ((2 * (ofs_y + box_h - 1 - row) - 1) * 11556) >> 9;
}

static bool )" << n << R"(_shifted_glyph_dsc(const lv_font_t * font, lv_font_glyph_dsc_t * dsc,
                                  uint32_t letter, uint32_t letter_next)
{
    const )" << n << R"(_shifted_font_t * shifted = (const )" << n << R"(_shifted_font_t *)font;
    if (!shifted->base->get_glyph_dsc(shifted->base, dsc, letter, letter_next))
        return false;
    if (shifted->slant && dsc->box_w > 0 && dsc->box_h > 0) {
        /* Room for the lowest row on the left and the highest on the right */
        const int32_t left = )" << n << R"(_slant(dsc->ofs_y, dsc->box_h, dsc->box_h - 1) >> 8;
        const int32_t right = ()" << n << R"(_slant(dsc->ofs_y, dsc->box_h, 0) >> 8) + 1;
        dsc->ofs_x = (int16_t)(dsc->ofs_x + left);
        dsc->box_w = (uint16_t)(dsc->box_w + right - left);
    }
    dsc->ofs_x = (int16_t)(dsc->ofs_x + shifted->right);
    dsc->ofs_y = (int16_t)(dsc->ofs_y + shifted->shift);
    return true;
}

/* Writes the glyph into `draw_buf`; the bitmap of `base` may be a cached one
 * that is not to be changed */
static const void * )" << n << R"(_shifted_glyph_bitmap(lv_font_glyph_dsc_t * dsc, lv_draw_buf_t * draw_buf)
{
    const )" << n << R"(_shifted_font_t * shifted = (const )" << n << R"(_shifted_font_t *)dsc->resolved_font;
    const lv_font_t * base = shifted->base;
)" << (emojiFonts.isEmpty() ? ""_L1 : R"(    if (dsc->format == LV_FONT_GLYPH_FORMAT_IMAGE) { /* a color emoji, as it is */
        lv_font_glyph_dsc_t image = *dsc;
        image.resolved_font = base;
        const void * bitmap = base->get_glyph_bitmap(&image, draw_buf);
        dsc->entry = image.entry;
        return bitmap;
    }
)"_L1) << R"(    if (draw_buf == NULL)
        return NULL;
    /* The glyph as `base` described it */
    lv_font_glyph_dsc_t glyph = *dsc;
    glyph.resolved_font = base;
    glyph.entry = NULL;
    glyph.ofs_x = (int16_t)(dsc->ofs_x - shifted->right);
    glyph.ofs_y = (int16_t)(dsc->ofs_y - shifted->shift);
    int32_t left = 0;
    if (shifted->slant) {
        left = )" << n << R"(_slant(glyph.ofs_y, glyph.box_h, glyph.box_h - 1) >> 8;
        const int32_t right = ()" << n << R"(_slant(glyph.ofs_y, glyph.box_h, 0) >> 8) + 1;
        glyph.ofs_x = (int16_t)(glyph.ofs_x - left);
        glyph.box_w = (uint16_t)(dsc->box_w - (right - left));
    }
    const lv_draw_buf_t * bitmap = base->get_glyph_bitmap(&glyph, draw_buf);
    if (bitmap == NULL)
        return NULL;
    const int32_t in_w = glyph.box_w;
    for (int32_t y = 0; y < dsc->box_h; ++y) {
        const uint8_t * in = bitmap->data + (uint32_t)y * bitmap->header.stride;
        uint8_t * out = draw_buf->data + (uint32_t)y * draw_buf->header.stride;
        int32_t offset = 0; /* of the row in the wider box, and the rest in 1/256 px */
        int32_t part = 0;
        if (shifted->slant) {
            const int32_t slant = )" << n << R"(_slant(glyph.ofs_y, glyph.box_h, y);
            offset = (slant >> 8) - left;
            part = slant & 0xFF;
        }
        for (int32_t x = 0; x < dsc->box_w; ++x) {
            int32_t coverage;
            if (shifted->slant) {
                const int32_t i = x - offset;
                const int32_t here = i >= 0 && i < in_w ? in[i] : 0;
                const int32_t before = i >= 1 && i <= in_w ? in[i - 1] : 0;
                coverage = (here * (256 - part) + before * part + 128) >> 8;
            } else {
                coverage = in[x];
            }
            out[x] = shifted->ink != NULL ? shifted->ink[coverage] : (uint8_t)coverage;
        }
    }
    if (base->release_glyph != NULL && glyph.entry != NULL)
        base->release_glyph(base, &glyph);
    lv_draw_buf_flush_cache(draw_buf, NULL);
    return draw_buf;
}

static const lv_font_t * )" << n << R"(_shifted_font()" << n << R"(_shifted_font_t * shifted, const lv_font_t * base,
                                  const uint8_t * ink, bool slant, int32_t shift, int32_t right)
{
    shifted->font = *base;
    shifted->font.get_glyph_dsc = )" << n << R"(_shifted_glyph_dsc;
    shifted->font.get_glyph_bitmap = )" << n << R"(_shifted_glyph_bitmap;
)" << (emojiFonts.isEmpty()
              ? "    shifted->font.release_glyph = NULL; /* nothing of `base` is kept */\n"_L1
              : "    /* Only of a color emoji something is kept (dsc->entry) */\n"
                "    shifted->font.release_glyph = base->release_glyph;\n"_L1) << R"(    shifted->font.static_bitmap = 0;
    shifted->base = base;
    shifted->ink = ink;
    /* A built-in font writes its bitmap into the draw buffer itself, at its own
     * width: it stays upright */
    shifted->slant = slant && base->get_glyph_bitmap != lv_font_get_bitmap_fmt_txt;
    shifted->shift = shift;
    shifted->right = right;
    return &shifted->font;
}
)";
    }
    if (usesPlaceMarker) {
        out << "\n/* Moves a list marker, placed for the top left of the label that is its\n";
        out << " * parent's first child, to where the label draws its character `letter`: the\n";
        out << " * start of the marker's item, after LVGL wrapped and aligned the lines */\n";
        out << "static void " << baseName << "_place_marker(lv_obj_t * marker, uint32_t letter)\n";
        out << "{\n";
        out << "    lv_obj_t * label = lv_obj_get_child(lv_obj_get_parent(marker), 0);\n";
        out << "    lv_point_t pos;\n";
        out << "    lv_obj_update_layout(label);\n";
        out << "    lv_label_get_letter_pos(label, letter, &pos);\n";
        out << "    lv_obj_set_pos(marker, lv_obj_get_style_x(marker, LV_PART_MAIN) + pos.x,\n";
        out << "                   lv_obj_get_style_y(marker, LV_PART_MAIN) + pos.y);\n";
        out << "}\n";
    }
    if (usesWarpText) {
        const QString n = baseName;
        out << R"(
/* Photoshop's Warp Text (lvglTextWarp in the exporter): where the warp puts the
 * point (x, y) of the text box. The style numbers: 1 arc, 2 arc lower, 3 arc
 * upper, 4 bulge, 5 shell lower, 6 shell upper, 7 flag, 8 wave, 9 fish,
 * 10 rise, 11 fisheye, 12 inflate, 13 squeeze, 14 twist. The forms were fitted
 * on Photoshop's own renders; they approximate its warp. */
typedef struct {
    int32_t style;
    float bend, hdist, vdist; /* -1 .. 1 */
    float x, y, w, h;         /* the text box */
} )" << n << R"(_warp_t;

/* The point of an arc through the ends of the box edge at height y0, the
 * middle moved by the arc up (dir 1) or down (dir -1) for a positive theta */
static void )" << n << R"(_warp_edge(const )" << n << R"(_warp_t * w, float theta, float y0, float dir, float s,
                                  float * ox, float * oy)
{
    const float a = fabsf(theta) / 2.0f;
    if (a < 1e-4f) {
        *ox = w->x + w->w / 2.0f + s * w->w / 2.0f;
        *oy = y0;
        return;
    }
    const float r = (w->w / 2.0f) / sinf(a);
    *ox = w->x + w->w / 2.0f + r * sinf(s * a);
    *oy = y0 - dir * (theta < 0 ? -1.0f : 1.0f) * r * (cosf(s * a) - cosf(a));
}

static void )" << n << R"(_warp_point(const )" << n << R"(_warp_t * w, float x, float y, float * ox, float * oy)
{
    const float pi = 3.14159265f;
    const float cx = w->x + w->w / 2.0f;
    const float cy = w->y + w->h / 2.0f;
    const float bottom = w->y + w->h;
    float b = w->bend;
    const float u = (x - w->x) / w->w;
    const float s = 2.0f * u - 1.0f;
    /* The horizontal distortion scales the heights before the bend */
    y = cy + (y - cy) * (1.0f + 0.6f * w->hdist * s);
    /* Arc and shell bend the other way as mirror images */
    int mirror = 0;
    if (w->style == 1 || w->style == 5 || w->style == 6) {
        mirror = (b < 0) != (w->style == 5);
        b = fabsf(b);
        if (mirror)
            y = 2.0f * cy - y;
    }
    const float v = (y - w->y) / w->h;
    const float t = 2.0f * v - 1.0f;
    float X = x;
    float Y = y;
    float tx, ty, bx, by;
    switch (w->style) {
    case 1: { /* arc: the bottom edge stays the chord */
        const float theta = b * pi;
        if (theta > 1e-4f) {
            const float rb = (w->w / 2.0f) / sinf(theta / 2.0f);
            const float c = bottom + rb * cosf(theta / 2.0f);
            const float r = rb + (bottom - y);
            const float phi = (x - cx) / w->w * theta;
            X = cx + r * sinf(phi);
            Y = c - r * cosf(phi);
        }
        break; }
    case 2: /* arc lower */
        )" << n << R"(_warp_edge(w, 1.07f * b * pi, bottom, -1.0f, s, &bx, &by);
        X = x * (1.0f - v) + bx * v;
        Y = w->y * (1.0f - v) + by * v;
        break;
    case 3: /* arc upper */
        )" << n << R"(_warp_edge(w, 0.88f * b * pi, w->y, 1.0f, s, &tx, &ty);
        X = tx * (1.0f - v) + x * v;
        Y = ty * (1.0f - v) + bottom * v;
        break;
    case 4: /* bulge */
        )" << n << R"(_warp_edge(w, 0.85f * b * pi, w->y, 1.0f, s, &tx, &ty);
        )" << n << R"(_warp_edge(w, 1.26f * 0.85f * b * pi, bottom, -1.0f, s, &bx, &by);
        X = tx * (1.0f - v) + bx * v;
        Y = ty * (1.0f - v) + by * v;
        break;
    case 5:
    case 6: { /* shell (lower: mirrored above) */
        const float theta = 0.42f * b * pi;
        if (theta > 1e-4f) {
            const float rb = (w->w / 2.0f) / sinf(theta / 2.0f);
            const float r = rb + (bottom - y) * (1.0f + 0.75f * (1.0f - s * s));
            const float phi = s * theta / 2.0f;
            X = cx + r * sinf(phi);
            Y = bottom + rb - r * cosf(phi);
        }
        break; }
    case 7: /* flag */
        Y = y - 0.6f * b * w->h * sinf(2.0f * pi * u - 0.11f);
        break;
    case 8: /* wave */
        Y = y + 0.175f * b * w->h * sinf(2.0f * pi * u + 0.5f * t);
        break;
    case 9: /* fish */
        Y = cy + (y - cy) * (1.0f + 1.03f * b * sinf(2.0f * pi * u - 0.04f));
        break;
    case 10: /* rise */
        Y = y + b * w->h * (1.6f * (1.0f - u) + 0.75f * (1.0f - u) * (1.0f - u));
        break;
    case 11: { /* fisheye */
        const float m = 1.0f + 0.68f * b * fmaxf(0.0f, 1.0f - 1.075f * s * s - t * t);
        X = cx + (x - cx) * m;
        Y = cy + (y - cy) * m;
        break; }
    case 12: /* inflate */
        X = cx + (x - cx) * (1.0f + 0.431f * b * (1.0f - t * t));
        Y = cy + (y - cy) * (1.0f + 0.506f * b * (1.0f - s * s));
        break;
    case 13: /* squeeze */
        X = cx + (x - cx) * (1.0f - 0.4125f * b * (1.0f - t * t));
        Y = cy + (y - cy) * (1.0f + 0.506f * b * (1.0f - s * s));
        break;
    case 14: /* twist */
        X = x + 0.8f * b * (y - cy) * (1.0f + 0.45f * s * s);
        Y = cy + (y - cy) * (1.0f - 0.525f * b);
        break;
    default:
        break;
    }
    if (mirror)
        Y = 2.0f * cy - Y;
    /* The vertical distortion is a perspective after the bend */
    if (w->vdist != 0.0f) {
        const float k = 1.2f * w->vdist;
        const float ss = (X - cx) / (w->w / 2.0f);
        const float tt = (Y - cy) / (w->h / 2.0f);
        const float den = 1.0f - k * tt;
        if (fabsf(den) > 1e-4f) {
            Y = cy + w->h / 2.0f * (tt - k) / den;
            X = cx + w->w / 2.0f * (1.0f - k * k) * ss / den;
        }
    }
    *ox = X;
    *oy = Y;
}

/* Draws the single line of `label` (its text, font and text styles) along the
 * warp: one label per glyph, its centre where the warp puts it and turned and
 * scaled by the warp there. The glyphs keep their own shape: the bending inside
 * a glyph is not drawn. The box and the baseline are given from the label's
 * top left; the glyphs are spread over the box width. */
static void )" << n << R"(_warp_text(lv_obj_t * label, int32_t style, float bend, float hdist, float vdist,
                                  float box_x, float box_y, float box_w, float box_h, float baseline)
{
    const )" << n << R"(_warp_t w = { style, bend, hdist, vdist, box_x, box_y, box_w, box_h };
    const char * text = lv_label_get_text(label);
    const lv_font_t * font = lv_obj_get_style_text_font(label, LV_PART_MAIN);
    if (text == NULL || font == NULL || box_w <= 0.0f || box_h <= 0.0f)
        return;
    const int32_t space = lv_obj_get_style_text_letter_space(label, LV_PART_MAIN);
    const int32_t line_height = lv_font_get_line_height(font);
    const int32_t from_top = line_height - font->base_line; /* a glyph label's baseline */
    const int32_t pad = line_height / 4 + 1; /* room for glyphs wider than their advance */

    /* The advance width of the line */
    float total = 0.0f;
    uint32_t i = 0;
    int32_t glyphs = 0;
    while (text[i] != '\0') {
        const uint32_t letter = lv_text_encoded_next(text, &i);
        uint32_t j = i;
        const uint32_t next = text[i] != '\0' ? lv_text_encoded_next(text, &j) : 0;
        total += (float)lv_font_get_glyph_width(font, letter, next) + (float)(glyphs > 0 ? space : 0);
        ++glyphs;
    }
    if (total <= 0.0f)
        return;
    const float fx = box_w / total; /* the line stretched to the box */

    lv_obj_remove_flag(label, LV_OBJ_FLAG_SCROLLABLE);
    float pen = 0.0f;
    /* What the turned and scaled glyphs cover, from the label's top left */
    float min_x = 1e9f, min_y = 1e9f, max_x = -1e9f, max_y = -1e9f;
    i = 0;
    while (text[i] != '\0') {
        const uint32_t start = i;
        const uint32_t letter = lv_text_encoded_next(text, &i);
        uint32_t j = i;
        const uint32_t next = text[i] != '\0' ? lv_text_encoded_next(text, &j) : 0;
        const int32_t advance = lv_font_get_glyph_width(font, letter, next);
        const float x = pen;
        pen += (float)(advance + space);
        if (letter == ' ' || letter == '\t' || letter == 0xA0 || letter == 0x3000 || advance <= 0)
            continue;

        /* The glyph's centre and the warp's Jacobian there */
        const float gx = box_x + (x + (float)advance / 2.0f) * fx;
        const float gy = box_y + box_h / 2.0f;
        const float hx = fmaxf((float)advance / 2.0f, 2.0f);
        const float hy = box_h / 4.0f;
        float px, py, x0, y0, x1, y1;
        )" << n << R"(_warp_point(&w, gx, gy, &px, &py);
        )" << n << R"(_warp_point(&w, gx - hx, gy, &x0, &y0);
        )" << n << R"(_warp_point(&w, gx + hx, gy, &x1, &y1);
        const float a = (x1 - x0) / (2.0f * hx);
        const float c = (y1 - y0) / (2.0f * hx);
        )" << n << R"(_warp_point(&w, gx, gy - hy, &x0, &y0);
        )" << n << R"(_warp_point(&w, gx, gy + hy, &x1, &y1);
        const float b2 = (x1 - x0) / (2.0f * hy);
        const float d = (y1 - y0) / (2.0f * hy);
        /* Turned with the warped vertical axis, scaled along both axes */
        const float angle = atan2f(-b2, d);
        const float scale_x = (a * cosf(angle) + c * sinf(angle)) * fx;
        const float scale_y = -b2 * sinf(angle) + d * cosf(angle);

        char glyph[8];
        const uint32_t length = i - start < sizeof(glyph) - 1 ? i - start : (uint32_t)sizeof(glyph) - 1;
        lv_memcpy(glyph, text + start, length);
        glyph[length] = '\0';
        lv_obj_t * g = lv_label_create(label);
        lv_label_set_text(g, glyph);
        lv_label_set_long_mode(g, LV_LABEL_LONG_MODE_CLIP);
        lv_obj_set_style_text_letter_space(g, 0, 0);
        lv_obj_set_style_text_align(g, LV_TEXT_ALIGN_CENTER, 0);
        const int32_t gw = advance + 2 * pad;
        lv_obj_set_size(g, gw, line_height);
        /* The pivot is the point of the glyph at the box's middle height */
        const int32_t pivot_x = gw / 2;
        const int32_t pivot_y = (int32_t)lroundf((float)from_top - (baseline - gy));
        lv_obj_set_pos(g, (int32_t)lroundf(px) - pivot_x, (int32_t)lroundf(py) - pivot_y);
        lv_obj_set_style_transform_pivot_x(g, pivot_x, 0);
        lv_obj_set_style_transform_pivot_y(g, pivot_y, 0);
        const int32_t rotation = (int32_t)lroundf(angle * 1800.0f / 3.14159265f);
        if (rotation != 0)
            lv_obj_set_style_transform_rotation(g, rotation, 0);
        const int32_t sx = LV_MAX(1, (int32_t)lroundf(scale_x * 256.0f));
        const int32_t sy = LV_MAX(1, (int32_t)lroundf(scale_y * 256.0f));
        if (sx != 256)
            lv_obj_set_style_transform_scale_x(g, sx, 0);
        if (sy != 256)
            lv_obj_set_style_transform_scale_y(g, sy, 0);
        const float reach = sqrtf((float)(gw * gw + line_height * line_height)) * (float)LV_MAX(256, LV_MAX(sx, sy)) / 256.0f + 2.0f;
        min_x = fminf(min_x, px - reach);
        min_y = fminf(min_y, py - reach);
        max_x = fmaxf(max_x, px + reach);
        max_y = fmaxf(max_y, py + reach);
    }
    lv_label_set_text(label, "");
    if (min_x > max_x)
        return;
    /* LVGL draws children only inside their parent: the label covers the
     * glyphs, which keep their place on the screen */
    const int32_t left = (int32_t)floorf(min_x);
    const int32_t top = (int32_t)floorf(min_y);
    lv_obj_set_pos(label, lv_obj_get_style_x(label, LV_PART_MAIN) + left, lv_obj_get_style_y(label, LV_PART_MAIN) + top);
    lv_obj_set_size(label, (int32_t)ceilf(max_x) - left, (int32_t)ceilf(max_y) - top);
    for (uint32_t k = 0; k < lv_obj_get_child_count(label); ++k) {
        lv_obj_t * g = lv_obj_get_child(label, (int32_t)k);
        lv_obj_set_pos(g, lv_obj_get_style_x(g, LV_PART_MAIN) - left, lv_obj_get_style_y(g, LV_PART_MAIN) - top);
    }
}
)";
    }
    if (usesWarpMesh) {
        const QString n = baseName;
        out << R"(
/* Photoshop's Warp Text drawn through the warp itself: every glyph is a label
 * with a font of its own, whose one bitmap is the glyph's coverage after the
 * warp. The coverage is computed here, once: the glyph of the font file at 8
 * times the size (4 times when the heap is short), each of its pixels carried
 * through the warp (4 x 4 samples) and added up in the pixels of the screen
 * it lands on. Nothing is stored in the export but the text and the warp. */
typedef struct {
    lv_font_t font;
    int32_t w, h;
    uint8_t coverage[1]; /* w * h */
} )" << n << R"(_warp_glyph_t;

static bool )" << n << R"(_warp_glyph_dsc(const lv_font_t * font, lv_font_glyph_dsc_t * dsc,
                                  uint32_t letter, uint32_t letter_next)
{
    const )" << n << R"(_warp_glyph_t * glyph = (const )" << n << R"(_warp_glyph_t *)font;
    LV_UNUSED(letter_next);
    dsc->adv_w = (uint16_t)glyph->w;
    dsc->box_w = (uint16_t)glyph->w;
    dsc->box_h = (uint16_t)glyph->h;
    dsc->ofs_x = 0;
    dsc->ofs_y = 0;
    dsc->stride = 0;
    dsc->format = LV_FONT_GLYPH_FORMAT_A8;
    dsc->is_placeholder = 0;
    dsc->req_raw_bitmap = 0;
    dsc->outline_stroke_width = 0;
    dsc->gid.index = letter;
    dsc->entry = NULL;
    return true;
}

static const void * )" << n << R"(_warp_glyph_bitmap(lv_font_glyph_dsc_t * dsc, lv_draw_buf_t * draw_buf)
{
    const )" << n << R"(_warp_glyph_t * glyph = (const )" << n << R"(_warp_glyph_t *)dsc->resolved_font;
    if (draw_buf == NULL)
        return NULL;
    for (int32_t y = 0; y < glyph->h; ++y)
        lv_memcpy(draw_buf->data + (uint32_t)y * draw_buf->header.stride, glyph->coverage + y * glyph->w, (size_t)glyph->w);
    lv_draw_buf_flush_cache(draw_buf, NULL);
    return draw_buf;
}

static void )" << n << R"(_warp_glyph_delete_cb(lv_event_t * e)
{
    lv_free(lv_event_get_user_data(e));
}

/* The warp: a bicubic Bezier patch over the text box. `points` are its 4 x 4
 * control points (x, y), row by row from the top; the horizontal distortion
 * scales the heights about the box's middle line before the patch. */
typedef struct {
    const float * points;
    float hdist;
    float x, y, w, h; /* the text box */
} )" << n << R"(_warp_patch_t;

static void )" << n << R"(_warp_patch_point(const )" << n << R"(_warp_patch_t * patch, float x, float y, float * out)
{
    const float u = (x - patch->x) / patch->w;
    const float v = 0.5f + ((y - patch->y) / patch->h - 0.5f) * (1.0f + patch->hdist * (2.0f * u - 1.0f));
    const float bu[4] = { (1 - u) * (1 - u) * (1 - u), 3 * (1 - u) * (1 - u) * u, 3 * (1 - u) * u * u, u * u * u };
    const float bv[4] = { (1 - v) * (1 - v) * (1 - v), 3 * (1 - v) * (1 - v) * v, 3 * (1 - v) * v * v, v * v * v };
    float px = 0.0f, py = 0.0f;
    for (int j = 0; j < 4; ++j) {
        for (int i = 0; i < 4; ++i) {
            const float b = bu[i] * bv[j];
            px += b * patch->points[(j * 4 + i) * 2];
            py += b * patch->points[(j * 4 + i) * 2 + 1];
        }
    }
    out[0] = px;
    out[1] = py;
}

#if LV_USE_TINY_TTF && LV_TINY_TTF_FILE_SUPPORT
/* Whether `size` bytes can be had from LVGL's heap in one piece. TinyTTF and
 * LVGL stop in an assertion, or write through a null pointer, when they run
 * out of memory: the mesh asks here before every step that allocates. */
static bool )" << n << R"(_warp_room(size_t size)
{
    void * probe = lv_malloc(size);
    if (probe == NULL)
        return false;
    lv_free(probe);
    return true;
}

/* The mesh with the glyphs read at `scale` times the size. False, with the
 * label as it was, when it cannot be drawn in full. */
static bool )" << n << R"(_warp_mesh_at(lv_obj_t * label, const char * path, int32_t size, int32_t scale,
                                     const )" << n << R"(_warp_patch_t * patch, float baseline)
{
    /* SMALL: what a label, its text and styles or a kerning pair take at
     * most. WORK: what TinyTTF takes to fill a glyph, its bitmap aside (the
     * outline, its edges and two scan lines), with a quarter of the bitmap
     * for the edges a large outline has more of. */
    enum { SAMPLES = 4, SMALL = 2048, WORK = 24576 };
    const char * text = lv_label_get_text(label);
    const uint32_t first = lv_obj_get_child_count(label);
    const int32_t space = lv_obj_get_style_text_letter_space(label, LV_PART_MAIN);
    if (!)" << n << R"(_warp_room(4 * SMALL))
        return false;
    /* Without TinyTTF's cache: it would keep every large bitmap until the
     * font is destroyed */
    lv_font_t * big = lv_tiny_ttf_create_file_ex(path, size * scale, LV_FONT_KERNING_NORMAL, 0);
    if (big == NULL)
        return false;

    /* The advance width of the line */
    float total = 0.0f;
    uint32_t i = 0;
    int32_t glyphs = 0;
    bool ok = true;
    while (ok && text[i] != '\0') {
        const uint32_t letter = lv_text_encoded_next(text, &i);
        uint32_t j = i;
        const uint32_t next = text[i] != '\0' ? lv_text_encoded_next(text, &j) : 0;
        lv_font_glyph_dsc_t dsc;
        lv_memzero(&dsc, sizeof(dsc));
        ok = )" << n << R"(_warp_room(SMALL) && big->get_glyph_dsc(big, &dsc, letter, next);
        total += (float)dsc.adv_w / (float)scale + (float)(glyphs > 0 ? space : 0);
        ++glyphs;
    }
    ok = ok && total > 0.0f;
    const float fx = ok ? patch->w / total : 1.0f; /* the line stretched to the box */

    float pen = 0.0f;
    int32_t min_x = INT32_MAX, min_y = INT32_MAX, max_x = INT32_MIN, max_y = INT32_MIN;
    i = 0;
    while (ok && text[i] != '\0') {
        const uint32_t start = i;
        const uint32_t letter = lv_text_encoded_next(text, &i);
        uint32_t j = i;
        const uint32_t next = text[i] != '\0' ? lv_text_encoded_next(text, &j) : 0;
        lv_font_glyph_dsc_t dsc;
        lv_memzero(&dsc, sizeof(dsc));
        ok = false; /* until this glyph is drawn */
        if (!)" << n << R"(_warp_room(SMALL) || !big->get_glyph_dsc(big, &dsc, letter, next))
            break;
        /* A letter the font file lacks: the helper without the file's glyphs
         * draws the line as LVGL draws such a letter */
        if (dsc.format != LV_FONT_GLYPH_FORMAT_A8 || dsc.box_w == 0 || dsc.box_h == 0)
            break;
        const float origin = patch->x + pen * fx;
        pen += (float)dsc.adv_w / (float)scale + (float)space;

        /* Where the corner (column, row) of the glyph's pixels is before the
         * warp. TinyTTF's bitmap has an empty row at the bottom that ofs_y
         * does not count: the top is ofs_y + box_h - 1 above the base line. */
        const float left = origin + (float)dsc.ofs_x / (float)scale * fx;
        const float top = baseline - (float)(dsc.ofs_y + dsc.box_h - 1) / (float)scale;
        const float step_x = fx / (float)scale;
        const float step_y = 1.0f / (float)scale;
        const int32_t in_w = dsc.box_w;
        const int32_t in_h = dsc.box_h;

        /* What the warped glyph covers: the warp of its outline box */
        float lo_x = 1e9f, lo_y = 1e9f, hi_x = -1e9f, hi_y = -1e9f;
        for (int32_t k = 0; k <= 2 * (in_w + in_h); ++k) {
            const int32_t column = k <= in_w ? k : k <= in_w + in_h ? in_w : k <= 2 * in_w + in_h ? 2 * in_w + in_h - k : 0;
            const int32_t row = k <= in_w ? 0 : k <= in_w + in_h ? k - in_w : k <= 2 * in_w + in_h ? in_h : 2 * (in_w + in_h) - k;
            float p[2];
            )" << n << R"(_warp_patch_point(patch, left + (float)column * step_x, top + (float)row * step_y, p);
            lo_x = fminf(lo_x, p[0]);
            lo_y = fminf(lo_y, p[1]);
            hi_x = fmaxf(hi_x, p[0]);
            hi_y = fmaxf(hi_y, p[1]);
        }
        /* Not a box to draw (a warp that is not a number, or far off) */
        if (!(lo_x > -16384.0f && lo_y > -16384.0f && hi_x < 16384.0f && hi_y < 16384.0f))
            break;
        const int32_t out_x = (int32_t)floorf(lo_x) - 1;
        const int32_t out_y = (int32_t)floorf(lo_y) - 1;
        const int32_t out_w = (int32_t)ceilf(hi_x) + 1 - out_x;
        const int32_t out_h = (int32_t)ceilf(hi_y) + 1 - out_y;
        if (out_w <= 0 || out_h <= 0 || out_w > 4096 || out_h > 4096)
            break;

        /* Room for all this glyph takes, asked in one piece before any of
         * it: the coverage and its sums, the corners, TinyTTF's bitmap and
         * its work, the glyph's label */
        const size_t out_size = (size_t)out_w * (size_t)out_h;
        const size_t in_size = ((size_t)in_w + 8) * (size_t)in_h + 256;
        const size_t corners_size = sizeof(float) * 4 * (size_t)(in_w + 1);
        if (!)" << n << R"(_warp_room(sizeof()" << n << R"(_warp_glyph_t) + out_size * (1 + sizeof(float)) + corners_size
                                   + in_size + in_size / 4 + WORK + 4 * SMALL))
            break;
        )" << n << R"(_warp_glyph_t * glyph = lv_malloc(sizeof()" << n << R"(_warp_glyph_t) + out_size);
        float * sum = lv_malloc(sizeof(float) * out_size);
        float * corners = lv_malloc(corners_size);
        dsc.resolved_font = big;
        const lv_draw_buf_t * bitmap = glyph != NULL && sum != NULL && corners != NULL
            ? (const lv_draw_buf_t *)big->get_glyph_bitmap(&dsc, NULL) : NULL;
        if (bitmap == NULL) {
            lv_free(glyph);
            lv_free(sum);
            lv_free(corners);
            break;
        }
        for (size_t k = 0; k < out_size; ++k)
            sum[k] = 0.0f;
        /* The warped corners of the pixel row above and of the one below */
        float * above = corners;
        float * below = corners + 2 * (in_w + 1);
        for (int32_t x = 0; x <= in_w; ++x)
            )" << n << R"(_warp_patch_point(patch, left + (float)x * step_x, top, above + 2 * x);
        for (int32_t y = 0; y < in_h; ++y) {
            const uint8_t * in = bitmap->data + (uint32_t)y * bitmap->header.stride;
            for (int32_t x = 0; x <= in_w; ++x)
                )" << n << R"(_warp_patch_point(patch, left + (float)x * step_x, top + (float)(y + 1) * step_y, below + 2 * x);
            for (int32_t x = 0; x < in_w; ++x) {
                if (in[x] == 0)
                    continue;
                const float * a = above + 2 * x; /* top left, then top right */
                const float * b = below + 2 * x; /* bottom left, then bottom right */
                /* The pixel's coverage times the area it has after the warp,
                 * shared by its samples */
                const float area = 0.5f * fabsf((b[2] - a[0]) * (b[1] - a[3]) - (b[0] - a[2]) * (b[3] - a[1]));
                const float part = (float)in[x] * area / (float)(SAMPLES * SAMPLES);
                for (int32_t sy = 0; sy < SAMPLES; ++sy) {
                    const float t = ((float)sy + 0.5f) / (float)SAMPLES;
                    const float lx = a[0] + (b[0] - a[0]) * t, ly = a[1] + (b[1] - a[1]) * t;
                    const float rx = a[2] + (b[2] - a[2]) * t, ry = a[3] + (b[3] - a[3]) * t;
                    for (int32_t sx = 0; sx < SAMPLES; ++sx) {
                        const float s = ((float)sx + 0.5f) / (float)SAMPLES;
                        const int32_t px = (int32_t)floorf(lx + (rx - lx) * s) - out_x;
                        const int32_t py = (int32_t)floorf(ly + (ry - ly) * s) - out_y;
                        if (px >= 0 && px < out_w && py >= 0 && py < out_h)
                            sum[py * out_w + px] += part;
                    }
                }
            }
            float * swap = above;
            above = below;
            below = swap;
        }
        if (big->release_glyph != NULL)
            big->release_glyph(big, &dsc);
        for (size_t k = 0; k < out_size; ++k)
            glyph->coverage[k] = (uint8_t)LV_MIN(255, (int32_t)lroundf(sum[k]));
        lv_free(sum);
        lv_free(corners);

        glyph->font = *big;
        glyph->font.get_glyph_dsc = )" << n << R"(_warp_glyph_dsc;
        glyph->font.get_glyph_bitmap = )" << n << R"(_warp_glyph_bitmap;
        glyph->font.release_glyph = NULL;
        glyph->font.dsc = NULL;
        glyph->font.fallback = NULL;
        glyph->font.static_bitmap = 0;
        glyph->font.line_height = out_h;
        glyph->font.base_line = 0;
        glyph->w = out_w;
        glyph->h = out_h;

        char one[8];
        const uint32_t length = i - start < sizeof(one) - 1 ? i - start : (uint32_t)sizeof(one) - 1;
        lv_memcpy(one, text + start, length);
        one[length] = '\0';
        lv_obj_t * g = )" << n << R"(_warp_room(4 * SMALL) ? lv_label_create(label) : NULL;
        if (g == NULL) {
            lv_free(glyph);
            break;
        }
        lv_obj_add_event_cb(g, )" << n << R"(_warp_glyph_delete_cb, LV_EVENT_DELETE, glyph);
        lv_obj_set_style_text_font(g, &glyph->font, 0);
        lv_obj_set_style_text_letter_space(g, 0, 0);
        lv_obj_set_style_text_line_space(g, 0, 0);
        lv_obj_set_style_text_align(g, LV_TEXT_ALIGN_LEFT, 0);
        lv_label_set_long_mode(g, LV_LABEL_LONG_MODE_CLIP);
        lv_label_set_text(g, one);
        lv_obj_set_pos(g, out_x, out_y);
        lv_obj_set_size(g, out_w, out_h);
        min_x = LV_MIN(min_x, out_x);
        min_y = LV_MIN(min_y, out_y);
        max_x = LV_MAX(max_x, out_x + out_w);
        max_y = LV_MAX(max_y, out_y + out_h);
        ok = true;
    }
    lv_tiny_ttf_destroy(big);
    if (!ok || min_x > max_x || !)" << n << R"(_warp_room(SMALL)) {
        /* Not the whole line: none of it */
        while (lv_obj_get_child_count(label) > first)
            lv_obj_delete(lv_obj_get_child(label, -1));
        return false;
    }
    lv_obj_remove_flag(label, LV_OBJ_FLAG_SCROLLABLE);
    lv_label_set_text(label, "");
    /* LVGL draws children only inside their parent: the label covers the
     * glyphs, which keep their place on the screen */
    lv_obj_set_pos(label, lv_obj_get_style_x(label, LV_PART_MAIN) + min_x, lv_obj_get_style_y(label, LV_PART_MAIN) + min_y);
    lv_obj_set_size(label, max_x - min_x, max_y - min_y);
    for (uint32_t k = first; k < lv_obj_get_child_count(label); ++k) {
        lv_obj_t * g = lv_obj_get_child(label, (int32_t)k);
        lv_obj_set_pos(g, lv_obj_get_style_x(g, LV_PART_MAIN) - min_x, lv_obj_get_style_y(g, LV_PART_MAIN) - min_y);
    }
    return true;
}
#endif

/* Draws the single line of `label` (its text and text styles) through the
 * warp, with the glyphs of the font file `path` at `size` px. The box, the
 * control points and the baseline are given from the label's top left; the
 * line is spread over the box width.
 *
 * False, with the label as it was, when the line cannot be drawn in full:
 * the font file cannot be loaded or LVGL's heap is too small (the export
 * calls this only for a line whose letters are all in the file). The caller
 * then draws the line with <base>_warp_text, which moves and turns whole
 * glyphs and does not bend them: on such a host the text warp is
 * approximated, which the export cannot know and its report does not say.
 *
 * The heap it needs (LV_MEM_SIZE with LVGL's built-in allocator), free and in
 * one piece while a glyph is computed: up to (8 * size) * (8 * size) bytes
 * and 48 KB, for a 24 px font 84 KB. Without it the glyphs are read at 4
 * times the size, which takes a quarter of the first part (24 px: 57 KB) and
 * draws the strokes a little less exactly. What stays allocated is one byte
 * per pixel of each warped glyph's box, and a label per glyph as
 * <base>_warp_text has. */
static bool )" << n << R"(_warp_mesh(lv_obj_t * label, const char * path, int32_t size, float hdist, const float * points,
                                  float box_x, float box_y, float box_w, float box_h, float baseline)
{
#if LV_USE_TINY_TTF && LV_TINY_TTF_FILE_SUPPORT
    const )" << n << R"(_warp_patch_t patch = { points, hdist, box_x, box_y, box_w, box_h };
    const char * text = lv_label_get_text(label);
    if (text == NULL || text[0] == '\0' || size <= 0 || box_w <= 0.0f || box_h <= 0.0f)
        return false;
    return )" << n << R"(_warp_mesh_at(label, path, size, 8, &patch, baseline)
        || )" << n << R"(_warp_mesh_at(label, path, size, 4, &patch, baseline);
#else
    LV_UNUSED(label);
    LV_UNUSED(path);
    LV_UNUSED(size);
    LV_UNUSED(hdist);
    LV_UNUSED(points);
    LV_UNUSED(box_x);
    LV_UNUSED(box_y);
    LV_UNUSED(box_w);
    LV_UNUSED(box_h);
    LV_UNUSED(baseline);
    return false;
#endif
}
)";
    }
    if (usesVector) {
        out << "\n#if LV_USE_VECTOR_GRAPHIC && LV_USE_CANVAS\n";
        out << "/* Frees the draw buffer of a vector-drawn shape's canvas with the canvas */\n";
        out << "static void qpsd_canvas_delete_cb(lv_event_t * e)\n";
        out << "{\n";
        out << "    lv_draw_buf_destroy((lv_draw_buf_t *)lv_event_get_user_data(e));\n";
        out << "}\n";
        out << "#endif\n";
    }

    if (usesDissolve) {
        out << "\nstatic void " << baseName << "_dissolve_delete_cb(lv_event_t * e)\n";
        out << R"({
    lv_draw_buf_destroy((lv_draw_buf_t *)lv_event_get_user_data(e));
}

/* Photoshop's Dissolve: shows opa of 255 pixels of obj and hides the others,
 * chosen by a hash of their position. x, y, w and h are the box of obj on the
 * canvas. Without memory for the mask obj is drawn translucent instead. */
)";
        out << "static void " << baseName << "_dissolve(lv_obj_t * obj, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t opa)\n";
        out << R"({
    lv_draw_buf_t * mask = lv_draw_buf_create((uint32_t)w, (uint32_t)h, LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO);
    if (mask == NULL) {
        lv_obj_set_style_opa(obj, (lv_opa_t)opa, 0);
        return;
    }
    for (int32_t row = 0; row < h; ++row) {
        uint8_t * dst = mask->data + (uint32_t)row * mask->header.stride;
        for (int32_t col = 0; col < w; ++col) {
            uint32_t n = ((uint32_t)(x + col) * 0x8da6b343u) ^ ((uint32_t)(y + row) * 0xd8163841u);
            n = (n ^ (n >> 15)) * 0x2c1b3c6du;
            n = (n ^ (n >> 12)) * 0x297a2d39u;
            n ^= n >> 15;
            dst[col] = n % 255u < opa ? 255 : 0;
        }
    }
    lv_obj_set_style_bitmap_mask_src(obj, mask, 0);
)";
        out << "    lv_obj_add_event_cb(obj, " << baseName << "_dissolve_delete_cb, LV_EVENT_DELETE, mask);\n";
        out << "}\n";
    }

    if (usesSatin) {
        out << "\nstatic void " << baseName << "_satin_delete_cb(lv_event_t * e)\n";
        out << R"({
    lv_draw_buf_destroy((lv_draw_buf_t *)lv_event_get_user_data(e));
}

/* 255 * the share of 0..n around the middle of pixel i, blurred over width
 * (a box of half the width, twice) */
)";
        out << "static int32_t " << baseName << "_satin_cover(int32_t i, int32_t n, int32_t width)\n";
        out << R"({
    const float s = (float)width / 2.0f;
    float cover = 0.0f;
    for (int32_t edge = 0; edge < 2; ++edge) {
        float d = ((float)i + 0.5f - (edge ? (float)n : 0.0f)) / s;
        d = LV_CLAMP(-1.0f, d, 1.0f);
        const float inside = d < 0.0f ? (1.0f + d) * (1.0f + d) / 2.0f : 1.0f - (1.0f - d) * (1.0f - d) / 2.0f;
        cover += edge ? -inside : inside;
    }
    return (int32_t)(cover * 255.0f + 0.5f);
}

/* Photoshop's inverted satin: shows obj, which covers a layer of w x h, where
 * the layer blurred over width and moved by (dx, dy) and by (-dx, -dy) agree.
 * Without memory for the mask it is a box with a soft edge instead. */
)";
        out << "static void " << baseName << "_satin(lv_obj_t * obj, int32_t w, int32_t h, int32_t dx, int32_t dy, int32_t width)\n";
        out << R"({
    lv_draw_buf_t * mask = lv_draw_buf_create((uint32_t)w, (uint32_t)h, LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO);
    uint8_t * columns = mask != NULL ? lv_malloc(2 * (size_t)w) : NULL;
    if (columns == NULL) {
        if (mask != NULL)
            lv_draw_buf_destroy(mask);
        const int32_t spread = width / 2;
        const int32_t left = LV_ABS(dx) + spread;
        const int32_t top = LV_ABS(dy) + spread;
        const lv_color_t color = lv_obj_get_style_bg_color(obj, 0);
        const lv_opa_t opa = lv_obj_get_style_bg_opa(obj, 0);
        lv_obj_set_pos(obj, left, top);
        lv_obj_set_size(obj, w - 2 * left, h - 2 * top);
        lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
        lv_obj_set_style_shadow_width(obj, width, 0);
        lv_obj_set_style_shadow_spread(obj, spread, 0);
        lv_obj_set_style_shadow_color(obj, color, 0);
        lv_obj_set_style_shadow_opa(obj, opa, 0);
        /* LVGL cuts the shadow out 1 px inside the object */
        lv_obj_t * fill = lv_obj_create(obj);
        lv_obj_remove_style_all(fill);
        lv_obj_set_pos(fill, 1, 1);
        lv_obj_set_size(fill, w - 2 * left - 2, h - 2 * top - 2);
        lv_obj_set_style_bg_color(fill, color, 0);
        lv_obj_set_style_bg_opa(fill, opa, 0);
        return;
    }
    for (int32_t x = 0; x < w; ++x) {
        columns[2 * x] = (uint8_t))" << baseName << R"(_satin_cover(x - dx, w, width);
        columns[2 * x + 1] = (uint8_t))" << baseName << R"(_satin_cover(x + dx, w, width);
    }
    for (int32_t y = 0; y < h; ++y) {
        uint8_t * dst = mask->data + (uint32_t)y * mask->header.stride;
        const int32_t y1 = )" << baseName << R"(_satin_cover(y - dy, h, width);
        const int32_t y2 = )" << baseName << R"(_satin_cover(y + dy, h, width);
        for (int32_t x = 0; x < w; ++x) {
            const int32_t a = columns[2 * x] * y1;
            const int32_t b = columns[2 * x + 1] * y2;
            dst[x] = (uint8_t)(255 - (LV_ABS(a - b) + 127) / 255);
        }
    }
    lv_free(columns);
    lv_obj_set_style_bitmap_mask_src(obj, mask, 0);
)";
        out << "    lv_obj_add_event_cb(obj, " << baseName << "_satin_delete_cb, LV_EVENT_DELETE, mask);\n";
        out << "}\n";
    }

    out << "\nlv_obj_t * " << baseName << "_create(lv_obj_t * parent)\n";
    out << "{\n";

    for (const ExportedFont &font : std::as_const(exportedFonts)) {
        out << "    static const lv_font_t * " << font.variable << ";\n";
        out << "    if (" << font.variable << " == NULL)\n";
        out << "        " << font.variable << " = " << baseName << "_font(" << baseName.toUpper() << "_FONT_DIR \""
            << escapeCString(font.fileName) << "\", " << font.size << ", "
            << fontExpression(u"montserrat %1"_s.arg(font.size)) << ");\n";
    }
    for (const EmojiFont &font : std::as_const(emojiFonts)) {
        out << "    static const lv_font_t * " << font.variable << ";\n";
        out << "    if (" << font.variable << " == NULL)\n";
        out << "        " << font.variable << " = " << baseName << "_emoji_font(" << baseName.toUpper() << "_FONT_DIR \""
            << escapeCString(font.fileName) << "\", " << font.strike << ", " << font.size << ", " << font.up << ", "
            << font.metrics.lineHeight << ", " << font.metrics.baseLine << ", "
            << fontExpression(u"montserrat %1"_s.arg(font.size)) << ");\n";
    }
    if (!exportedFonts.isEmpty() || !emojiFonts.isEmpty())
        out << "\n";
    for (const ShiftedFont &font : std::as_const(shiftedFonts)) {
        out << "    static " << baseName << "_shifted_font_t " << font.variable << "_dsc;\n";
        out << "    static const lv_font_t * " << font.variable << ";\n";
        out << "    if (" << font.variable << " == NULL)\n";
        out << "        " << font.variable << " = " << baseName << "_shifted_font(&" << font.variable << "_dsc, "
            << fontExpression(font.base) << ", "
            << (font.table >= 0 ? u"%1_ink%2"_s.arg(baseName).arg(font.table) : u"NULL"_s) << ", "
            << (font.slant ? "true" : "false") << ", " << font.shift << ", " << font.right << ");\n";
    }
    if (!shiftedFonts.isEmpty())
        out << "\n";

    for (const auto &grad : std::as_const(exportedGradients))
        emitGradient(out, grad);
    if (!exportedGradients.isEmpty())
        out << "\n";

    // Adjustment weight masks (outputAdjustment) as L8 images, run-length
    // encoded in the source and expanded once
    for (const AdjustmentMask &mask : std::as_const(exportedMasks)) {
        const QImage &w = mask.weight;
        const QString n = mask.name;
        out << "    static uint8_t " << n << "_data[" << w.width() << " * " << w.height() << "];\n";
        out << "    static lv_image_dsc_t " << n << ";\n";
        out << "    if (" << n << ".data == NULL) {\n";
        out << "        /* runs of { count, value } */\n";
        out << "        static const uint16_t runs[] = {";
        int column = 0;
        const auto emitRun = [&](int count, int value) {
            out << ((column++ % 12) == 0 ? "\n            "_L1 : " "_L1) << count << ", " << value << ",";
        };
        int runValue = -1;
        int runCount = 0;
        for (int y = 0; y < w.height(); ++y) {
            const uchar *line = w.constScanLine(y);
            for (int x = 0; x < w.width(); ++x) {
                if (line[x] == runValue && runCount < 65535) {
                    ++runCount;
                    continue;
                }
                if (runCount > 0)
                    emitRun(runCount, runValue);
                runValue = line[x];
                runCount = 1;
            }
        }
        if (runCount > 0)
            emitRun(runCount, runValue);
        out << "\n        };\n";
        out << "        uint32_t offset = 0;\n";
        out << "        for (uint32_t i = 0; i < sizeof(runs) / sizeof(runs[0]); i += 2) {\n";
        out << "            lv_memset(" << n << "_data + offset, (uint8_t)runs[i + 1], runs[i]);\n";
        out << "            offset += runs[i];\n";
        out << "        }\n";
        out << "        " << n << ".header.magic = LV_IMAGE_HEADER_MAGIC;\n";
        out << "        " << n << ".header.cf = LV_COLOR_FORMAT_L8;\n";
        out << "        " << n << ".header.w = " << w.width() << ";\n";
        out << "        " << n << ".header.h = " << w.height() << ";\n";
        out << "        " << n << ".header.stride = " << w.width() << ";\n";
        out << "        " << n << ".data_size = sizeof(" << n << "_data);\n";
        out << "        " << n << ".data = " << n << "_data;\n";
        out << "    }\n";
    }
    if (!exportedMasks.isEmpty())
        out << "\n";

    // Root object corresponds to the artboard/canvas
    out << "    lv_obj_t * root = lv_obj_create(parent);\n";
    Element rootCopy = root;
    const auto &attrs = rootCopy.attributes;
    out << "    lv_obj_set_pos(root, " << attrs.value("x"_L1, "0"_L1) << ", " << attrs.value("y"_L1, "0"_L1) << ");\n";
    out << "    lv_obj_set_size(root, " << attrs.value("width"_L1) << ", " << attrs.value("height"_L1) << ");\n";
    out << "    lv_obj_set_style_pad_all(root, 0, 0);\n";
    out << "    lv_obj_set_style_border_width(root, 0, 0);\n";
    out << "    lv_obj_set_style_radius(root, 0, 0);\n";
    out << "    lv_obj_set_style_bg_opa(root, 0, 0);\n";
    out << "    lv_obj_set_scrollbar_mode(root, LV_SCROLLBAR_MODE_OFF);\n";

    int counter = 0;
    for (const Element &child : std::as_const(rootCopy.children))
        emitElement(out, child, "root"_L1, 1, &counter, exportIds);

    out << "    return root;\n";
    out << "}\n";

    for (const auto &exp : exports) {
        out << "\nvoid " << baseName << "_set_" << exp.first << "_visible(bool visible)\n";
        out << "{\n";
        out << "    if (s_" << exp.first << " == NULL) return;\n";
        out << "    if (visible) lv_obj_remove_flag(s_" << exp.first << ", LV_OBJ_FLAG_HIDDEN);\n";
        out << "    else lv_obj_add_flag(s_" << exp.first << ", LV_OBJ_FLAG_HIDDEN);\n";
        out << "}\n";
    }

    return true;
}

QT_END_NAMESPACE

#include "lvgl.moc"
