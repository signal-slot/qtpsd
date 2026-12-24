// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdunsupportednames.h"

#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdCore/qpsdbevleffect.h>
#include <QtPsdCore/qpsddescriptor.h>
#include <QtPsdCore/qpsdenum.h>
#include <QtPsdCore/qpsdiglweffect.h>
#include <QtPsdCore/qpsdoglweffect.h>
#include <QtPsdCore/qpsdshadoweffect.h>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdGui/QPsdAdjustmentLayerItem>

QT_BEGIN_NAMESPACE

namespace QPsdUnsupportedNames {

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


} // namespace

QPsdBlend::Mode effectiveBlendMode(const QPsdAbstractLayerItem *item)
{
    return item->type() == QPsdAbstractLayerItem::Folder ? groupBlendMode(item) : item->record().blendMode();
}

QString layerEffectName(LayerEffect effect)
{
    return QString::fromLatin1(layerEffectNames[effect]);
}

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


QString adjustmentLayerAttribute(const QPsdAbstractLayerItem *item)
{
    const auto *adjustment = dynamic_cast<const QPsdAdjustmentLayerItem *>(item);
    const QString kind = adjustment ? adjustmentKindName(adjustment->adjustmentKey()) : QString();
    return kind.isEmpty() ? u"adjustment layer"_s : u"adjustment layer %1"_s.arg(kind);
}

} // namespace QPsdUnsupportedNames

QT_END_NAMESPACE
