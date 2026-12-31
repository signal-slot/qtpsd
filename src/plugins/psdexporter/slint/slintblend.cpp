// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdExporter/qpsdunsupportednames.h>

#include <QtCore/QtMath>

#include <functional>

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
        { "clrd", u"Clarity and Dehaze"_s }, { "grnA", u"Grain"_s },
    };
    const auto it = names.constFind(key);
    if (it != names.constEnd())
        return *it;
    return QString::fromLatin1(key).trimmed();
}

// ---- Blend modes ------------------------------------------------------------
//
// Slint composites with alpha only: y = (1 - a) x + a c, one a for the three
// channels. A blend mode is drawn natively in two cases, where the layer keeps
// its element and only its colour (and opacity) is written differently. No
// pixel is blended or saved.
//
// C. Everything beneath the layer is one opaque colour: the blend function of
//    that colour and the layer's colour is a colour known at export time.
// B. The layer is one neutral grey and what lies beneath is opaque: Multiply,
//    Screen, Hard Light and Exclusion are then such a y for any x.
//
// Otherwise the layer is drawn as Normal and the blend mode is reported.

// What one layer puts into an area (blendContent)
struct SlintBlendContent {
    enum Kind {
        None,   // no pixel
        Flat,   // color at alpha everywhere
        Opaque, // opaque everywhere, of unknown or several colours
        Any,    // anything drawn over what lies beneath
        Adjust, // what lies beneath in adjusted colours (planAdjustments)
        Broken, // may remove what lies beneath (knockout)
    };
    Kind kind = Any;
    QRgb color = 0;
    qreal alpha = 1;
    QPsdBlend::Mode mode = QPsdBlend::Normal;
    qreal fill = 1; // fill opacity
    const QPsdAdjustmentLayerItem *adjustment = nullptr; // Adjust only
};

struct SlintBlendLeaf {
    SlintSource source = SlintSource::Other;
    QRect extents;
    bool hard = false; // opaque all over extents
};

// The blend function over one opaque backdrop colour
static QRgb slintBlendColor(const SlintBlendFold &fold, QRgb source)
{
    QImage backdrop(1, 1, QImage::Format_ARGB32_Premultiplied);
    backdrop.setPixel(0, 0, fold.backdrop | 0xff000000);
    QImage pixel(1, 1, QImage::Format_ARGB32_Premultiplied);
    pixel.setPixel(0, 0, source | 0xff000000);
    QtPsdGui::customBlend(backdrop, pixel, fold.mode, 1.0);
    return backdrop.pixel(0, 0) | 0xff000000;
}

static bool slintIsWhite(QRgb color)
{
    return (color & 0xffffff) == 0xffffff;
}

// The modes that treat the fill opacity differently from the layer opacity
static bool slintBlendUsesFill(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::ColorBurn:
    case QPsdBlend::LinearBurn:
    case QPsdBlend::ColorDodge:
    case QPsdBlend::LinearDodge:
    case QPsdBlend::VividLight:
    case QPsdBlend::LinearLight:
    case QPsdBlend::HardMix:
    case QPsdBlend::Difference:
        return true;
    default:
        return false;
    }
}

// Whether the fold is known to give Photoshop's colour. The last group was
// compared with Photoshop over white only.
static bool slintBlendIsExact(const SlintBlendFold &fold, qreal fillOpacity)
{
    if (fillOpacity < 1.0 && slintBlendUsesFill(fold.mode))
        return false;
    switch (fold.mode) {
    case QPsdBlend::Multiply:
    case QPsdBlend::Screen:
    case QPsdBlend::Overlay:
    case QPsdBlend::Darken:
    case QPsdBlend::Lighten:
    case QPsdBlend::DarkerColor:
    case QPsdBlend::LighterColor:
    case QPsdBlend::Difference:
    case QPsdBlend::Exclusion:
    case QPsdBlend::Subtract:
    case QPsdBlend::Divide:
    case QPsdBlend::HardLight:
    case QPsdBlend::PinLight:
    case QPsdBlend::LinearBurn:
    case QPsdBlend::LinearDodge:
    case QPsdBlend::LinearLight:
        return true;
    case QPsdBlend::ColorBurn:
    case QPsdBlend::ColorDodge:
    case QPsdBlend::VividLight:
    case QPsdBlend::HardMix:
    case QPsdBlend::SoftLight:
    case QPsdBlend::Hue:
    case QPsdBlend::Saturation:
    case QPsdBlend::Color:
    case QPsdBlend::Luminosity:
        return slintIsWhite(fold.backdrop);
    default:
        return false;
    }
}

std::optional<QColor> slintBlendOverColor(QPsdBlend::Mode mode, const QColor &base, const QColor &color, qreal opacity)
{
    const SlintBlendFold fold { mode, base.rgb() };
    if (!slintBlendIsExact(fold, 1.0))
        return std::nullopt;
    return slintMixColor(base, QColor(slintBlendColor(fold, color.rgb())), opacity);
}

// Over white, whatever the source: the source itself
static bool slintBlendKeepsSource(const SlintBlendFold &fold)
{
    return slintIsWhite(fold.backdrop)
        && (fold.mode == QPsdBlend::Multiply || fold.mode == QPsdBlend::Darken
            || fold.mode == QPsdBlend::LinearBurn || fold.mode == QPsdBlend::DarkerColor);
}

// Over white, whatever the source: white
static bool slintBlendGivesWhite(const SlintBlendFold &fold)
{
    if (!slintIsWhite(fold.backdrop))
        return false;
    switch (fold.mode) {
    case QPsdBlend::Screen:
    case QPsdBlend::Lighten:
    case QPsdBlend::LinearDodge:
    case QPsdBlend::ColorDodge:
    case QPsdBlend::ColorBurn:
    case QPsdBlend::Overlay:
    case QPsdBlend::SoftLight:
        return true;
    default:
        return false;
    }
}

// Straight lines of the source colour over a given backdrop: they also hold
// between gradient stops and for mixtures of source colours
static bool slintBlendIsLinear(const SlintBlendFold &fold)
{
    return slintBlendGivesWhite(fold) || fold.mode == QPsdBlend::Multiply || fold.mode == QPsdBlend::Screen
        || fold.mode == QPsdBlend::Exclusion || fold.mode == QPsdBlend::Overlay;
}

static bool slintCanFold(const SlintBlendFold &fold, SlintSource source)
{
    switch (source) {
    case SlintSource::Flat:
        return true;
    case SlintSource::Gradient:
        return slintBlendIsLinear(fold);
    case SlintSource::Pixels:
        return slintBlendGivesWhite(fold);
    case SlintSource::Other:
        break;
    }
    return false;
}

// The contents (top first) drawn onto what lies beneath them
static SlintBackdrop slintComposite(const QList<SlintBlendContent> &contents, SlintBackdrop below)
{
    using Content = SlintBlendContent;
    for (auto it = contents.crbegin(); it != contents.crend(); ++it) {
        const Content &c = *it;
        switch (c.kind) {
        case Content::None:
            break;
        case Content::Broken:
            return {};
        case Content::Opaque:
            below = { SlintBackdrop::Opaque };
            break;
        case Content::Any: // whatever is drawn onto an opaque picture, it stays opaque
            below = { below.isColor() || below.kind == SlintBackdrop::Opaque ? SlintBackdrop::Opaque
                                                                              : SlintBackdrop::Unknown };
            break;
        case Content::Adjust:
            if (below.isColor())
                below.color = slintAdjustColors(c.adjustment, { below.color }).first();
            break;
        case Content::Flat: {
            const bool covers = c.alpha >= 1;
            if (covers && (c.mode == QPsdBlend::Normal || below.kind == SlintBackdrop::Nothing)) {
                below = { SlintBackdrop::Color, c.color };
                break;
            }
            if (!below.isColor()) {
                if (covers || below.kind == SlintBackdrop::Opaque)
                    below = { SlintBackdrop::Opaque };
                else
                    below = { SlintBackdrop::Unknown };
                break;
            }
            QRgb color = c.color;
            if (c.mode != QPsdBlend::Normal) {
                const SlintBlendFold fold { c.mode, below.color };
                if (!slintBlendIsExact(fold, c.fill)) {
                    below = { SlintBackdrop::Opaque };
                    break;
                }
                color = slintBlendColor(fold, color);
            }
            const auto mix = [&](int b, int s) { return qRound(b + (s - b) * c.alpha); };
            below.color = qRgb(mix(qRed(below.color), qRed(color)), mix(qGreen(below.color), qGreen(color)),
                               mix(qBlue(below.color), qBlue(color)));
            break; }
        }
    }
    return below;
}

static int slintBlendFlag(const QHash<QByteArray, QVariant> &info, const char *key, int fallback)
{
    const auto it = info.constFind(key);
    return it != info.constEnd() && it->canConvert<quint8>() ? int(it->value<quint8>()) : fallback;
}

static bool slintHasKnockout(const QPsdAbstractLayerItem *item)
{
    return slintBlendFlag(item->record().additionalLayerInformation(), "knko", 0) != 0;
}

// Blending options that change which pixels or channels blend, and 32-bit
// layers, which Photoshop blends in linear light
bool slintHasSpecialBlending(const QPsdAbstractLayerItem *item)
{
    const auto record = item->record();
    const auto info = record.additionalLayerInformation();
    return slintHasKnockout(item) || record.layerBlendingRangesData().hasBlendIf()
        || !info.value("brst").value<QList<qint32>>().isEmpty()
        || record.imageData().header().depth() == 32;
}

bool slintHasEffects(const QPsdAbstractLayerItem *item)
{
    return item->layerBlur() > 0 || !slintLayerEffects(item).isEmpty();
}

// A group that draws more than its own layers: the background of an artboard,
// or the content of a component master (outputFolder). A fold of the group
// neither checks nor recolours these
bool slintDrawsMoreThanLayers(const QPsdAbstractLayerItem *item)
{
    const auto *folder = static_cast<const QPsdFolderLayerItem *>(item);
    return (folder->artboardRect().isValid() && folder->artboardBackground() != Qt::transparent)
        || !folder->referencedComponent().isEmpty();
}

bool slintHasMask(const QPsdAbstractLayerItem *item)
{
    return !item->layerMask().isNull()
        || (item->type() != QPsdAbstractLayerItem::Shape
            && item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None);
}

bool slintIsClipped(const QPsdExporterTreeItemModel *model, const QModelIndex &index)
{
    return model->layerItem(index)->record().clipping() == QPsdLayerRecord::NonBase
        && index.row() + 1 < model->rowCount(index.parent());
}

// A layer whose place or look the exported component can change at run time
bool slintIsChangeable(const QPsdExporterTreeItemModel::ExportHint &hint)
{
    return !hint.id.isEmpty() && (hint.interactive || !hint.properties.isEmpty());
}

SlintPixels slintScanPixels(const QImage &source, const QRect &area)
{
    SlintPixels ret;
    const QRect rect = area & source.rect();
    const QImage image = source.copy(rect).convertToFormat(QImage::Format_ARGB32);
    int left = rect.width(), right = -1, top = -1, bottom = -1;
    int alpha = -1;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const QRgb pixel = line[x];
            const int a = qAlpha(pixel);
            if (alpha < 0)
                alpha = a;
            ret.flat = ret.flat && a == alpha;
            ret.opaque = ret.opaque && a == 255;
            ret.hard = ret.hard && (a == 0 || a == 255);
            if (a == 0)
                continue;
            if (ret.empty) {
                ret.empty = false;
                ret.color = pixel;
                top = y;
            }
            ret.oneColor = ret.oneColor && (pixel & 0xffffff) == (ret.color & 0xffffff);
            left = qMin(left, x);
            right = qMax(right, x);
            bottom = y;
        }
    }
    if (!ret.empty)
        ret.bounds = QRect(QPoint(left, top), QPoint(right, bottom)).translated(rect.topLeft());
    return ret;
}

// The outline of a shape's fill in document coordinates
static QPainterPath slintFillPath(const QPsdShapeLayerItem *shape)
{
    const auto info = shape->pathInfo();
    QPainterPath path;
    switch (info.type) {
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
        path.addRect(info.rect);
        break;
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: {
        const qreal radius = qMin(info.radius, qMin(info.rect.width(), info.rect.height()) / 2);
        path.addRoundedRect(info.rect, radius, radius);
        break; }
    case QPsdAbstractLayerItem::PathInfo::Path:
        path = info.path;
        break;
    case QPsdAbstractLayerItem::PathInfo::None:
        path.addRect(QRectF(QPointF(0, 0), shape->rect().size()));
        break;
    }
    return path.translated(shape->rect().topLeft());
}

static bool slintFillIsRect(const QPsdShapeLayerItem *shape)
{
    const auto info = shape->pathInfo();
    return info.type == QPsdAbstractLayerItem::PathInfo::None || info.type == QPsdAbstractLayerItem::PathInfo::Rectangle
        || (info.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle && info.radius <= 0);
}

static qreal slintPenWidth(const QPsdShapeLayerItem *shape)
{
    return shape->pen().style() == Qt::NoPen ? 0 : qMax<qreal>(1.0, shape->pen().widthF());
}

// Which colours the element of a shape, image or text is written in; colors
// takes those of a Flat source, with their alpha
SlintSource slintBlendSource(const QPsdAbstractLayerItem *item, const QGradient *gradient, QList<QRgb> *colors)
{
    switch (item->type()) {
    case QPsdAbstractLayerItem::Image: {
        const QImage image = item->image();
        const SlintPixels pixels = slintScanPixels(image, image.rect());
        if (pixels.empty)
            return SlintSource::Other;
        if (!pixels.oneColor)
            return SlintSource::Pixels;
        colors->append(pixels.color | 0xff000000);
        return SlintSource::Flat; }
    case QPsdAbstractLayerItem::Shape: {
        const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
        const QPen pen = shape->pen();
        if (pen.style() != Qt::NoPen) {
            // A translucent stroke mixes with the fill beneath it
            if (!slintPlainPen(pen) || pen.color().alpha() < 255)
                return SlintSource::Other;
            colors->append(pen.color().rgba());
        }
        if (gradient) {
            const auto type = gradient->type();
            return type == QGradient::LinearGradient || type == QGradient::RadialGradient
                    || type == QGradient::ConicalGradient
                ? SlintSource::Gradient : SlintSource::Other;
        }
        if (shape->brush().style() == Qt::SolidPattern)
            colors->append(shape->brush().color().rgba());
        else if (shape->brush().style() != Qt::NoBrush || !shape->vscgPatternId().isEmpty())
            return SlintSource::Other;
        return SlintSource::Flat; }
    case QPsdAbstractLayerItem::Text: {
        const auto runs = static_cast<const QPsdTextLayerItem *>(item)->runs();
        for (const auto &run : runs) {
            // Colour emoji bring their own colours
            for (const char32_t c : run.text.toUcs4()) {
                if ((c >= 0x1F000 && c <= 0x1FAFF) || (c >= 0x2600 && c <= 0x27BF))
                    return SlintSource::Other;
            }
            colors->append(run.color.rgba());
        }
        return runs.isEmpty() ? SlintSource::Other : SlintSource::Flat; }
    default:
        break;
    }
    return SlintSource::Other;
}

} // namespace SlintExport

using namespace SlintExport;

const QGradient *QPsdExporterSlintPlugin::blendGradient(const QPsdAbstractLayerItem *item)
{
    return item->type() == QPsdAbstractLayerItem::Shape
        ? effectiveGradient(static_cast<const QPsdShapeLayerItem *>(item)) : nullptr;
}

// The canvas area a layer or the visible layers of a group may draw into
QRect QPsdExporterSlintPlugin::blendExtents(const QModelIndex &index) const
{
    return blendBounds(index) & QRect(QPoint(0, 0), model()->size());
}

// The same, not limited to the canvas
QRect QPsdExporterSlintPlugin::blendBounds(const QModelIndex &index) const
{
    const auto *item = model()->layerItem(index);
    if (!item)
        return {};
    QRect rect = item->rect();
    switch (item->type()) {
    case QPsdAbstractLayerItem::Folder: {
        const auto *folder = static_cast<const QPsdFolderLayerItem *>(item);
        rect = folder->artboardRect().isValid() || !folder->referencedComponent().isEmpty()
            ? rect | folder->artboardRect() : QRect();
        const auto addChildren = [&](const QModelIndex &parent, const QPoint &offset) {
            for (int i = 0; i < model()->rowCount(parent); ++i) {
                const QModelIndex child = model()->index(i, 0, parent);
                const auto *childItem = model()->layerItem(child);
                if (childItem && childItem->isVisible() && model()->layerHint(child).visible)
                    rect |= blendBounds(child).translated(offset);
            }
        };
        addChildren(index, {});
        // An instance draws the layers of its master (outputFolder), which may
        // reach out of its own rect
        if (!folder->referencedComponent().isEmpty() && model()->rowCount(index) == 0) {
            const QModelIndex master = slintComponentMaster(model(), folder->referencedComponent());
            if (master.isValid())
                addChildren(master, item->rect().topLeft() - model()->layerItem(master)->rect().topLeft());
        }
        break; }
    case QPsdAbstractLayerItem::Text: {
        const auto *text = static_cast<const QPsdTextLayerItem *>(item);
        // The element's box, unless it is in the space of a rotated text
        if (qAbs(text->transform().m12()) <= 0.001 && qAbs(text->transform().m21()) <= 0.001)
            rect |= computeTextBounds(text);
        break; }
    case QPsdAbstractLayerItem::Shape: {
        const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
        const int pen = qCeil(slintPenWidth(shape));
        rect = (rect | slintFillPath(shape).boundingRect().toAlignedRect()).adjusted(-pen, -pen, pen, pen);
        break; }
    case QPsdAbstractLayerItem::Image: {
        const QImage image = item->image();
        if (image.size() == rect.size())
            rect = slintScanPixels(image, image.rect()).bounds.translated(rect.topLeft());
        break; }
    default:
        break;
    }
    return rect;
}

// What the adjustment at index, as drawn, does to rect
SlintBlendContent QPsdExporterSlintPlugin::adjustContent(const QModelIndex &index, const QRect &rect) const
{
    using Content = SlintBlendContent;
    Content ret;
    const SlintAdjustPlan plan = adjustPlans.value(index);
    switch (plan.form) {
    case SlintAdjustPlan::Nothing:
        ret.kind = Content::None;
        break;
    case SlintAdjustPlan::Patch:
        if (!plan.rect.intersects(rect)) {
            ret.kind = Content::None;
        } else if (plan.rect.contains(rect)) {
            ret.kind = Content::Flat;
            ret.color = plan.color;
        }
        break;
    case SlintAdjustPlan::Recolor: {
        // Clarity and Dehaze recolour some of the layers only, a clipped
        // adjustment its base
        const auto *adjustment = static_cast<const QPsdAdjustmentLayerItem *>(model()->layerItem(index));
        if (!slintIsClipped(model(), index) && adjustment->adjustmentKey() != "clrd") {
            ret.kind = Content::Adjust;
            ret.adjustment = adjustment;
        }
        break; }
    case SlintAdjustPlan::Omitted:
        break;
    }
    return ret;
}

// What the layer at index, as exported, puts into rect
SlintBlendContent QPsdExporterSlintPlugin::blendContent(const QModelIndex &index, const QRect &rect) const
{
    using Content = SlintBlendContent;
    const auto *item = model()->layerItem(index);
    if (!item)
        return {};
    const auto hint = model()->layerHint(index);
    const auto type = item->type();

    if (slintIsChangeable(hint)) {
        // It may move or grow into rect, or be switched on or off there
        if (hint.properties.contains("position"_L1) || hint.properties.contains("size"_L1)
            || blendExtents(index).adjusted(-2, -2, 2, 2).intersects(rect))
            return {};
        return { Content::None };
    }
    if (!item->isVisible() || !hint.visible || hint.type == QPsdExporterTreeItemModel::ExportHint::Skip
        || hint.type == QPsdExporterTreeItemModel::ExportHint::Merged || isMergedSource(index))
        return { Content::None };
    if (type == QPsdAbstractLayerItem::Adjustment)
        return adjustContent(index, rect);
    // Effects may reach out of the layer
    if (slintHasEffects(item))
        return { slintHasKnockout(item) ? Content::Broken : Content::Any };

    const auto touches = [&] { return blendExtents(index).intersects(rect); };
    if (slintHasKnockout(item))
        return { touches() ? Content::Broken : Content::None };
    if (hint.type != QPsdExporterTreeItemModel::ExportHint::Embed || slintIsClipped(model(), index)
        || slintHasSpecialBlending(item))
        return { touches() ? Content::Any : Content::None };

    Content ret;
    ret.mode = QPsdUnsupportedNames::effectiveBlendMode(item);
    if (type != QPsdAbstractLayerItem::Folder && slintIsPlainBlend(ret.mode))
        ret.mode = QPsdBlend::Normal;
    ret.fill = item->fillOpacity();
    ret.alpha = computeEffectiveOpacity(item).opacity;
    if (ret.alpha <= 0)
        return { Content::None };
    // The layer's own colour, or opaque pixels, all over rect
    const auto flat = [&](QRgb color) {
        ret.kind = Content::Flat;
        ret.color = color | 0xff000000;
        ret.alpha *= qAlpha(color) / 255.0;
        // Without partial transparency Dissolve draws every pixel
        if (ret.mode == QPsdBlend::Dissolve) {
            if (ret.alpha < 1)
                return Content {};
            ret.mode = QPsdBlend::Normal;
        }
        return ret;
    };
    const auto opaque = [&] {
        ret.kind = ret.alpha >= 1 ? Content::Opaque : Content::Any;
        return ret;
    };

    switch (type) {
    case QPsdAbstractLayerItem::Folder: {
        const auto *folder = static_cast<const QPsdFolderLayerItem *>(item);
        if (folder->artboardRect().isValid() || !folder->referencedComponent().isEmpty())
            return { touches() ? Content::Any : Content::None };
        QList<Content> contents;
        blendLayersBelow(index, 0, rect, &contents);
        if (contents.isEmpty())
            return { Content::None };
        for (const auto &c : std::as_const(contents)) {
            if (c.kind == Content::Broken)
                return c;
        }
        // Only an isolated group is a picture of its own
        if (slintHasMask(item) || ret.mode == QPsdBlend::PassThrough || ret.mode == QPsdBlend::Invalid)
            return {};
        // One translucent colour stays one
        if (contents.size() == 1 && contents.first().kind == Content::Flat && contents.first().alpha < 1) {
            ret.alpha *= contents.first().alpha;
            return flat(contents.first().color);
        }
        const SlintBackdrop group = slintComposite(contents, { SlintBackdrop::Nothing });
        if (group.isColor())
            return flat(group.color);
        return group.kind == SlintBackdrop::Opaque ? opaque() : Content {}; }
    case QPsdAbstractLayerItem::Image: {
        if (!item->rect().intersects(rect))
            return { Content::None };
        const QImage image = item->image();
        if (image.size() != item->rect().size())
            return {};
        const SlintPixels pixels = slintScanPixels(image, rect.translated(-item->rect().topLeft()));
        if (pixels.empty)
            return { Content::None };
        if (slintHasMask(item) || !item->rect().contains(rect))
            return {};
        if (pixels.oneColor && pixels.flat)
            return flat(pixels.color);
        return pixels.opaque ? opaque() : Content {}; }
    case QPsdAbstractLayerItem::Shape: {
        const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
        const qreal pen = slintPenWidth(shape);
        // QPainterPath counts touching edges as crossing: rectangles are
        // compared as such
        const QPainterPath path = slintFillPath(shape);
        const bool isRect = slintFillIsRect(shape);
        // Path points are stored as 24-bit fractions of the canvas, so an edge
        // is a little off its pixel: by less than half a colour level
        const qreal grow = pen - 1.0 / 512;
        const QRectF area = QRectF(rect).adjusted(-grow, -grow, grow, grow);
        if (item->vectorMaskFeather() > 0 || item->vectorMaskDensity() < 255)
            return {};
        if (!(isRect ? path.boundingRect().intersects(area) : path.intersects(area)))
            return { Content::None };
        if (slintHasMask(item) || !(isRect ? path.boundingRect().contains(area) : path.contains(area)))
            return {};
        const QGradient *gradient = effectiveGradient(shape);
        QList<QRgb> colors;
        const auto source = slintBlendSource(shape, gradient, &colors);
        if (source == SlintSource::Flat && shape->brush().style() == Qt::SolidPattern)
            return flat(shape->brush().color().rgba());
        if (source == SlintSource::Gradient) {
            for (const auto &stop : gradient->stops()) {
                if (stop.second.alpha() < 255)
                    return {};
            }
            return opaque();
        }
        return {}; }
    default:
        break;
    }
    return { touches() ? Content::Any : Content::None };
}

// The contents of rect in the rows from row on (downwards) of parent, top
// first. True when the last one hides everything beneath it.
bool QPsdExporterSlintPlugin::blendLayersBelow(const QModelIndex &parent, int row, const QRect &rect,
                                               QList<SlintBlendContent> *contents) const
{
    using Content = SlintBlendContent;
    for (; row < model()->rowCount(parent); ++row) {
        const QModelIndex index = model()->index(row, 0, parent);
        const auto *item = model()->layerItem(index);
        const auto hint = model()->layerHint(index);
        // The layers of a pass-through group blend with what lies beneath it
        if (item && item->type() == QPsdAbstractLayerItem::Folder && item->isVisible() && hint.visible
            && hint.type == QPsdExporterTreeItemModel::ExportHint::Embed && !slintIsChangeable(hint)
            && QPsdUnsupportedNames::effectiveBlendMode(item) == QPsdBlend::PassThrough
            && computeEffectiveOpacity(item).opacity >= 1 && !slintHasMask(item) && !slintHasEffects(item)
            && !slintHasSpecialBlending(item) && !slintIsClipped(model(), index)
            && static_cast<const QPsdFolderLayerItem *>(item)->referencedComponent().isEmpty()
            && !static_cast<const QPsdFolderLayerItem *>(item)->artboardRect().isValid()) {
            if (blendLayersBelow(index, 0, rect, contents))
                return true;
            continue;
        }
        const Content content = blendContent(index, rect);
        if (content.kind == Content::None)
            continue;
        contents->append(content);
        if (content.kind == Content::Opaque || content.kind == Content::Broken
            || (content.kind == Content::Flat && content.alpha >= 1 && content.mode == QPsdBlend::Normal))
            return true;
    }
    return false;
}

SlintBackdrop QPsdExporterSlintPlugin::blendBackdrop(const QModelIndex &index, const QRect &rect) const
{
    using Content = SlintBlendContent;
    SlintBackdrop below;
    QList<Content> contents;

    if (slintIsClipped(model(), index)) {
        // A clipped layer blends with its base, which has to be all over
        // rect, and with the layers clipped to the base below it
        QModelIndex base = index;
        do {
            base = base.siblingAtRow(base.row() + 1);
            const Content content = blendContent(base, rect);
            if (content.kind == Content::None)
                continue;
            if (slintIsClipped(model(), base) || content.mode != QPsdBlend::Normal)
                return below;
            if (content.kind == Content::Flat && content.alpha >= 1)
                return { SlintBackdrop::Color, content.color };
            if (content.kind == Content::Opaque)
                below.kind = SlintBackdrop::Opaque;
            return below;
        } while (slintIsClipped(model(), base));
        return below;
    }

    QModelIndex layer = index;
    while (true) {
        const QModelIndex parent = layer.parent();
        if (blendLayersBelow(parent, layer.row() + 1, rect, &contents))
            break; // below stays Unknown: the last content hides it
        if (!parent.isValid()) {
            below.kind = SlintBackdrop::Nothing;
            // The page colour of a Figma document, drawn by the window
            const QColor canvas = model()->canvasColor();
            if (canvas.isValid() && canvas.alpha() == 255)
                below = { SlintBackdrop::Color, canvas.rgb() };
            else if (canvas.isValid() && canvas.alpha() > 0)
                below.kind = SlintBackdrop::Unknown;
            break;
        }
        const auto *folder = static_cast<const QPsdFolderLayerItem *>(model()->layerItem(parent));
        const QRect artboard = folder->artboardRect();
        const QColor background = folder->artboardBackground();
        if (artboard.isValid() && background.isValid() && background.alpha() > 0) {
            // Drawn at the folder's rect, or at the artboard of a PSD group
            const QRect drawnAt(folder->rect().isEmpty() ? artboard.topLeft() : folder->rect().topLeft(), artboard.size());
            if (background.alpha() == 255 && drawnAt.contains(rect))
                below = { SlintBackdrop::Color, background.rgb() };
            break;
        }
        const auto groupMode = QPsdUnsupportedNames::effectiveBlendMode(folder);
        if (groupMode == QPsdBlend::Invalid)
            break;
        if (groupMode != QPsdBlend::PassThrough) {
            below.kind = SlintBackdrop::Nothing; // isolated
            break;
        }
        // Out of a pass-through group, unless it can be somewhere else
        const auto hint = model()->layerHint(parent);
        if (hint.type != QPsdExporterTreeItemModel::ExportHint::Embed || slintIsChangeable(hint)
            || slintHasEffects(folder) || slintHasSpecialBlending(folder) || slintIsClipped(model(), parent))
            break;
        layer = parent;
    }

    return slintComposite(contents, below);
}

// The visible layers of a blended group, bottom first. False when one of them
// cannot be recoloured with the group.
bool QPsdExporterSlintPlugin::blendLeaves(const QModelIndex &folder, qreal opacity, QList<SlintBlendLeaf> *leaves) const
{
    for (int i = model()->rowCount(folder) - 1; i >= 0; --i) {
        const QModelIndex index = model()->index(i, 0, folder);
        const auto *item = model()->layerItem(index);
        const auto hint = model()->layerHint(index);
        if (!item || slintIsChangeable(hint))
            return false;
        if (!item->isVisible() || !hint.visible || hint.type == QPsdExporterTreeItemModel::ExportHint::Skip
            || hint.type == QPsdExporterTreeItemModel::ExportHint::Merged || isMergedSource(index)
            || adjustPlans.value(index).form == SlintAdjustPlan::Nothing)
            continue;
        if (hint.type != QPsdExporterTreeItemModel::ExportHint::Embed
            || item->type() == QPsdAbstractLayerItem::Adjustment || slintHasEffects(item)
            || slintHasSpecialBlending(item))
            return false;
        if (!slintIsPlainBlend(QPsdUnsupportedNames::effectiveBlendMode(item))) {
            const SlintBlendPlan plan = planBlend(index);
            if (!plan.exact || plan.flatColor)
                return false;
        }
        const qreal total = opacity * computeEffectiveOpacity(item).opacity;
        if (item->type() == QPsdAbstractLayerItem::Folder) {
            if (slintDrawsMoreThanLayers(item)
                || !blendLeaves(index, slintHasMask(item) ? 0 : total, leaves))
                return false;
            continue;
        }
        SlintBlendLeaf leaf;
        QList<QRgb> colors;
        leaf.source = slintBlendSource(item, blendGradient(item), &colors);
        leaf.extents = blendExtents(index);
        if (leaf.extents.isEmpty())
            continue;
        if (total >= 1 && !slintIsClipped(model(), index)) {
            const auto content = blendContent(index, leaf.extents);
            leaf.hard = content.kind == SlintBlendContent::Opaque
                || (content.kind == SlintBlendContent::Flat && content.alpha >= 1);
        }
        leaves->append(leaf);
    }
    return true;
}

// How the blend mode of the layer or group at index is drawn; the default
// plan (as Normal, reported) when no condition holds
SlintBlendPlan QPsdExporterSlintPlugin::planBlend(const QModelIndex &index) const
{
    const auto *item = model()->layerItem(index);
    if (!item || item->type() == QPsdAbstractLayerItem::Adjustment)
        return {};
    const auto mode = QPsdUnsupportedNames::effectiveBlendMode(item);
    if (slintIsPlainBlend(mode))
        return {};
    const auto hint = model()->layerHint(index);
    const bool isFolder = item->type() == QPsdAbstractLayerItem::Folder;
    // The formulas are those of 8 and 16-bit RGB and grayscale documents. The
    // content of an instance is a copy that lies somewhere else
    const auto colorMode = model()->guiLayerTreeItemModel()->colorMode();
    if ((colorMode != QPsdFileHeader::RGB && colorMode != QPsdFileHeader::Grayscale)
        || inlinedInstanceDepth > 0 || hint.type != QPsdExporterTreeItemModel::ExportHint::Embed
        || slintIsChangeable(hint) || slintHasEffects(item) || slintHasSpecialBlending(item))
        return {};
    // The layers clipped to this one blend with it before it blends
    for (int row = index.row() - 1; row >= 0; --row) {
        const QModelIndex above = index.siblingAtRow(row);
        if (slintIsClipped(model(), index) || !slintIsClipped(model(), above))
            break;
        if (model()->layerItem(above)->isVisible())
            return {};
    }
    const QRect extents = blendExtents(index);
    if (extents.isEmpty())
        return {};

    SlintBlendPlan plan;
    const qreal opacity = computeEffectiveOpacity(item).opacity;
    if (mode == QPsdBlend::Dissolve) {
        // Without a partly transparent pixel every pixel is drawn
        if (isFolder || opacity < 1 || slintHasMask(item))
            return {};
        if (item->type() == QPsdAbstractLayerItem::Image) {
            const QImage image = item->image();
            plan.exact = slintScanPixels(image, image.rect()).hard;
        } else {
            const auto content = blendContent(index, extents);
            plan.exact = content.kind == SlintBlendContent::Flat || content.kind == SlintBlendContent::Opaque;
        }
        return plan;
    }

    const SlintBackdrop backdrop = blendBackdrop(index, extents);
    if (backdrop.kind == SlintBackdrop::Nothing) {
        // Nothing to blend with: Normal
        plan.exact = item->fillOpacity() >= 1 || !slintBlendUsesFill(mode);
        return plan;
    }

    if (backdrop.isColor()) {
        const SlintBlendFold fold { mode, backdrop.color };
        const bool exact = slintBlendIsExact(fold, item->fillOpacity());
        if (slintBlendKeepsSource(fold)) {
            plan.exact = exact;
            return plan;
        }
        bool canFold = true;
        if (isFolder) {
            QList<SlintBlendLeaf> leaves;
            canFold = !slintDrawsMoreThanLayers(item) && blendLeaves(index, 1, &leaves);
            for (qsizetype i = 0; canFold && i < leaves.size(); ++i) {
                canFold = slintCanFold(fold, leaves.at(i).source);
                // Mixed colours can only be folded one by one on a line
                if (slintBlendIsLinear(fold) || leaves.at(i).hard)
                    continue;
                for (qsizetype j = 0; canFold && j < i; ++j)
                    canFold = !leaves.at(i).extents.intersects(leaves.at(j).extents);
            }
        } else {
            QList<QRgb> colors;
            canFold = slintCanFold(fold, slintBlendSource(item, blendGradient(item), &colors));
        }
        if (canFold) {
            plan.exact = exact;
            plan.fold = fold;
        }
        return plan;
    }

    if (backdrop.kind != SlintBackdrop::Opaque || isFolder)
        return plan;
    // Form B. With g the grey and o the opacity, over x:
    //   Multiply    x (1 - o (1 - g))            black at o (1 - g)
    //   Screen      x (1 - o g) + o g            white at o g
    //   Hard Light  Multiply by 2 g, or Screen with 2 g - 1
    //   Exclusion   x (1 - 2 o g) + o g          mid grey at 2 o g
    QList<QRgb> colors;
    if (slintBlendSource(item, blendGradient(item), &colors) != SlintSource::Flat || colors.isEmpty())
        return plan;
    const QRgb color = colors.first();
    for (const QRgb other : std::as_const(colors)) {
        if (other != color)
            return plan;
    }
    if (qRed(color) != qGreen(color) || qRed(color) != qBlue(color))
        return plan;
    const qreal g = qRed(color) / 255.0;
    switch (mode) {
    case QPsdBlend::Multiply:
        plan.flatColor = qRgb(0, 0, 0);
        plan.opacityFactor = 1 - g;
        break;
    case QPsdBlend::Screen:
        plan.flatColor = qRgb(255, 255, 255);
        plan.opacityFactor = g;
        break;
    case QPsdBlend::HardLight:
        plan.flatColor = g <= 0.5 ? qRgb(0, 0, 0) : qRgb(255, 255, 255);
        plan.opacityFactor = qAbs(1 - 2 * g);
        break;
    case QPsdBlend::Exclusion:
        if (g * opacity > 0.5)
            return plan;
        plan.flatColor = qRgb(128, 128, 128);
        plan.opacityFactor = 2 * g;
        break;
    default:
        return plan;
    }
    plan.exact = true;
    return plan;
}

// Writes the colours of the plan and of the blended groups around the layer
// into its element: Image.colorize, or the colours of the brushes. The alpha of
// every colour stays.
void QPsdExporterSlintPlugin::applyBlend(const SlintBlendPlan &plan, const QModelIndex &index, Element *element) const
{
    if (!plan.fold && !plan.flatColor && groupFolds.isEmpty())
        return;
    const auto blended = [&](QRgb color) {
        if (plan.flatColor)
            color = *plan.flatColor;
        if (plan.fold)
            color = slintBlendColor(*plan.fold, color);
        for (auto it = groupFolds.crbegin(); it != groupFolds.crend(); ++it)
            color = slintBlendColor(*it, color);
        return color;
    };

    const auto *item = model()->layerItem(index);
    if (item->type() == QPsdAbstractLayerItem::Image) {
        if (element->type != "Image"_L1)
            return;
        // An image of several colours is only folded to white (slintCanFold),
        // which does not depend on the colour
        const QImage image = item->image();
        const SlintPixels pixels = slintScanPixels(image, image.rect());
        const QRgb color = blended(pixels.color);
        if (!pixels.oneColor || (color & 0xffffff) != (pixels.color & 0xffffff))
            element->properties.insert("colorize"_L1, colorToSlint(QColor(color)));
    } else {
        const std::function<void(Element *)> recolor = [&](Element *e) {
            for (const auto &key : { "background"_L1, "fill"_L1, "border-color"_L1, "stroke"_L1, "color"_L1 }) {
                const auto it = e->properties.find(key);
                if (it == e->properties.end() || it->typeId() != QMetaType::QString)
                    continue;
                QString value = it->toString();
                for (qsizetype at = value.indexOf(u'#'); at >= 0; at = value.indexOf(u'#', at + 7)) {
                    const QRgb source = value.mid(at + 1, 6).toUInt(nullptr, 16);
                    value.replace(at, 7, QColor(blended(source)).name());
                }
                *it = value;
            }
            for (Element &child : e->children)
                recolor(&child);
        };
        recolor(element);
    }
    if (plan.flatColor)
        element->properties.insert("opacity"_L1, computeEffectiveOpacity(item).opacity * plan.opacityFactor);
}

// Reports what Slint cannot draw of a layer: an adjustment (planAdjustments),
// a blend mode, a clipping mask, masks and the layer effects the output
// functions did not draw (drawn). The layer's element is kept as it is.
void QPsdExporterSlintPlugin::reportOmissions(const QModelIndex &index) const
{
    const auto *item = model()->layerItem(index);
    if (!item)
        return;
    const auto type = item->type();
    if (type == QPsdAbstractLayerItem::Adjustment) {
        // Drawn in the colours of the layers beneath, or without effect
        if (adjustPlans.value(index).exact)
            return;
        const auto *adjustment = static_cast<const QPsdAdjustmentLayerItem *>(item);
        reportUnsupported(item, u"adjustment layer %1"_s.arg(slintAdjustmentName(adjustment->adjustmentKey())));
        return;
    }
    if (type == QPsdAbstractLayerItem::Shape && !drawn.nativeElement)
        reportShapeOmissions(static_cast<const QPsdShapeLayerItem *>(item));

    const auto blendMode = QPsdUnsupportedNames::effectiveBlendMode(item);
    if (!slintIsPlainBlend(blendMode) && !drawn.blend) {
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
    // elements, texts and groups are clipped to a (rounded) rectangle only
    if (type != QPsdAbstractLayerItem::Image && !drawn.layerMask && !layerMaskClip(index).hidesNothing)
        reportUnsupported(item, u"layer mask"_s);
    // A shape's vector mask is its geometry; other layers are clipped by
    // (rounded) rectangular masks only (slintMaskClip), with a hard edge at
    // full density
    if (item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None) {
        if (type != QPsdAbstractLayerItem::Shape && !drawn.groupClip) {
            reportUnsupported(item, u"vector mask"_s);
        } else {
            if (item->vectorMaskDensity() < 255 && !drawn.vectorMaskDensity)
                reportUnsupported(item, u"vector mask density"_s);
            if (item->vectorMaskFeather() > 0 && !drawn.vectorMaskFeather)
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
