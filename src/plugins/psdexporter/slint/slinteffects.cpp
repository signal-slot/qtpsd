// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/qpsdbevleffect.h>
#include <QtPsdCore/qpsdiglweffect.h>
#include <QtPsdCore/qpsdoglweffect.h>
#include <QtPsdCore/qpsdshadoweffect.h>

QT_BEGIN_NAMESPACE

namespace SlintExport {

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

} // namespace SlintExport

using namespace SlintExport;

void QPsdExporterSlintPlugin::outputShapeShadow(const QPsdShapeLayerItem *shape, Element *element) const
{
    const auto shapeShadow = parseDropShadow(shape->dropShadow());
    if (shapeShadow) {
        drawn.dropShadow = true;
        if (shapeShadow->spread > 0.001)
            reportUnsupported(shape, u"drop shadow spread"_s);
        element->properties.insert("drop-shadow-color", shapeShadow->color.name(QColor::HexArgb));
        const auto offset = dropShadowOffset(*shapeShadow, true);
        element->properties.insert("drop-shadow-offset-x", u"%1px"_s.ARGF(offset.x()));
        element->properties.insert("drop-shadow-offset-y", u"%1px"_s.ARGF(offset.y()));
        element->properties.insert("drop-shadow-blur", u"%1px"_s.ARGF(shapeShadow->blur));
    }
}

QT_END_NAMESPACE
