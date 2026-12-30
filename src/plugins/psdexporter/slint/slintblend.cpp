// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdBorder>

QT_BEGIN_NAMESPACE

namespace SlintExport {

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

} // namespace SlintExport

using namespace SlintExport;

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
        // Inner glow and satin are no longer painted into the layer image by
        // saveLayerImage: always reported
        case SlintEffect::DropShadow:
            isDrawn = drawn.dropShadow;
            break;
        case SlintEffect::Stroke:
            isDrawn = drawn.stroke && item->borders().size() <= 1;
            break;
        case SlintEffect::ColorOverlay:
            isDrawn = drawn.colorOverlay;
            break;
        case SlintEffect::GradientOverlay:
            isDrawn = drawn.gradientOverlay;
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

QT_END_NAMESPACE
