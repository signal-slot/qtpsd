// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtCore/QDir>
#include <QtCore/QScopeGuard>
#include <QtCore/QtMath>
#include <QtGui/QImage>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdgradientsampler.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <utility>

QT_BEGIN_NAMESPACE

// ---- Colour and gradient overlays of image layers ----------------------------
// The colorize property of an Image paints a colour or a gradient in the shape
// of the image's alpha, which is what an overlay with Normal blending does. The
// layer's own Image is colorized by an opaque overlay, which hides the pixels;
// a translucent one is a second Image of the same file on top. The file holds
// the layer's own pixels, no overlay is painted into it. A pattern overlay is a
// tiled Image in a clipping Rectangle (slintpattern.cpp): on an opaque
// rectangular layer only, nothing in Slint clips to another alpha.

namespace SlintExport {

using SlintOverlayData = QHash<QByteArray, QVariant>;

static qreal slintOverlayNumber(const SlintOverlayData &data, const QByteArray &key, qreal defaultValue)
{
    const QVariant v = data.value(key);
    const qreal number = v.metaType() == QMetaType::fromType<QPsdUnitFloat>()
        ? v.value<QPsdUnitFloat>().value() : defaultValue;
    return std::isfinite(number) ? number : defaultValue;
}

// Whether Normal blending gives what the blend mode gives, whatever lies
// beneath: black and white are the limits of these modes
static bool slintOverlayBlendsNormally(QPsdBlend::Mode mode, const QColor &color)
{
    if (slintIsPlainBlend(mode))
        return true;
    if (color == QColor(Qt::black))
        return mode == QPsdBlend::Multiply || mode == QPsdBlend::Darken;
    if (color == QColor(Qt::white))
        return mode == QPsdBlend::Screen || mode == QPsdBlend::Lighten;
    return false;
}

static SlintOverlay slintColorOverlay(const QPsdSofiEffect &effect)
{
    SlintOverlay ret;
    ret.color = QColor(effect.nativeColor());
    ret.blendMode = effect.blendMode();
    ret.opacity = qBound(0.0, effect.opacity(), 1.0);
    ret.drawable = ret.color.isValid() && slintOverlayBlendsNormally(ret.blendMode, ret.color);
    return ret;
}

static SlintOverlay slintColorOverlay(const SlintOverlayData &data)
{
    SlintOverlay ret;
    // The gradient sampler reads every colour class of a descriptor
    const auto stops = QtPsdGui::gradientSpecFromDescriptor(QVariantMap {
        { u"Clrs"_s, QVariantList { QVariantMap { { u"Clr "_s, data.value("Clr ") } } } } }).colorStops;
    if (!stops.isEmpty())
        ret.color = stops.constFirst().color;
    ret.opacity = qBound(0.0, slintOverlayNumber(data, "Opct", 100) / 100, 1.0);
    ret.blendMode = QPsdBlend::from(data.value("Md  ").value<QPsdEnum>().value());
    ret.drawable = ret.color.isValid() && slintOverlayBlendsNormally(ret.blendMode, ret.color);
    return ret;
}

static SlintOverlay slintGradientOverlay(const SlintOverlayData &data)
{
    SlintOverlay ret;
    ret.effect = SlintEffect::GradientOverlay;
    ret.opacity = qBound(0.0, slintOverlayNumber(data, "Opct", 100) / 100, 1.0);
    ret.spec = QtPsdGui::gradientSpecFromDescriptor(data.value("Grad"),
                                                    QString::fromLatin1(data.value("gs99").value<QPsdEnum>().value()),
                                                    data.value("Rvrs").toBool());
    const auto grad = data.value("Grad").value<QPsdDescriptor>().data();
    ret.spec.easeWeight = QtPsdGui::gradientEaseWeight(ret.spec.method, grad.contains("Intr") ? grad.value("Intr").toDouble() : 4096.0);
    if (const auto type = data.value("Type").value<QPsdEnum>().value(); !type.isEmpty())
        ret.type = type;
    ret.angle = slintOverlayNumber(data, "Angl", 90);
    if (const qreal scale = slintOverlayNumber(data, "Scl ", 100); scale > 0)
        ret.scale = scale / 100;
    const auto offset = data.value("Ofst").value<QPsdDescriptor>().data();
    ret.offset = QPointF(slintOverlayNumber(offset, "Hrzn", 0), slintOverlayNumber(offset, "Vrtc", 0)) / 100;
    ret.alignWithLayer = data.value("Algn", true).toBool();
    // Slint has no diamond gradient
    const bool known = ret.type == "Lnr " || ret.type == "Rflc" || ret.type == "Rdl " || ret.type == "Angl";
    ret.drawable = known && !ret.spec.colorStops.isEmpty()
        && slintIsPlainBlend(QPsdBlend::from(data.value("Md  ").value<QPsdEnum>().value()));
    return ret;
}

// The enabled colour and gradient overlays of a layer, bottom-most first:
// Photoshop stacks the colour overlays above the gradient overlays
static QList<SlintOverlay> slintOverlays(const QPsdAbstractLayerItem *item)
{
    QList<SlintOverlay> ret;
    const auto effects = slintLayerEffects(item); // none when they are switched off
    const auto info = item->record().additionalLayerInformation();
    const QVariant block = info.contains("lmfx") ? info.value("lmfx") : info.value("lfx2");
    const auto fx = block.value<QPsdDescriptor>().data();
    // The enabled entries of one kind; the "Multi" lists hold the top-most first
    const auto entries = [&fx](const char *single, const char *multi) {
        QList<SlintOverlayData> enabled;
        QVariantList list = fx.value(multi).toList();
        if (list.isEmpty() && fx.contains(single))
            list.append(fx.value(single));
        for (auto it = list.crbegin(); it != list.crend(); ++it) {
            const auto data = it->value<QPsdDescriptor>().data();
            if (data.value("enab", false).toBool())
                enabled.append(data);
        }
        return enabled;
    };
    if (effects.contains(SlintEffect::GradientOverlay)) {
        for (const auto &data : entries("GrFl", "gradientFillMulti"))
            ret.append(slintGradientOverlay(data));
    }
    if (effects.contains(SlintEffect::ColorOverlay)) {
        const auto colors = entries("SoFi", "solidFillMulti");
        QList<QPsdSofiEffect> parsed;
        for (const QVariant &effect : item->effects()) {
            // Without a descriptor these are the legacy lrFX effects
            if (effect.metaType() == QMetaType::fromType<QPsdSofiEffect>()
                && (block.isValid() || effect.value<QPsdSofiEffect>().isEnabled()))
                parsed.append(effect.value<QPsdSofiEffect>());
        }
        // The parsed effect of a single overlay has its CMYK colour taken
        // through the document's profile
        if (parsed.size() == 1 && colors.size() <= 1) {
            ret.append(slintColorOverlay(parsed.constFirst()));
        } else {
            for (const auto &data : colors)
                ret.append(slintColorOverlay(data));
        }
    }
    return ret;
}

// Stops between which Slint's linear mix stays within one level of colors,
// which are evenly spaced over 0..1
static QGradientStops slintOverlayStops(const QList<QRgb> &colors)
{
    const auto fits = [&colors](qsizetype from, qsizetype to) {
        const QRgb a = colors.at(from);
        const QRgb b = colors.at(to);
        for (qsizetype i = from + 1; i < to; ++i) {
            const qreal t = qreal(i - from) / (to - from);
            const QRgb c = colors.at(i);
            const auto off = [t](int a, int b, int c) { return qAbs(a + (b - a) * t - c) > 1.0; };
            if (off(qRed(a), qRed(b), qRed(c)) || off(qGreen(a), qGreen(b), qGreen(c))
                || off(qBlue(a), qBlue(b), qBlue(c)) || off(qAlpha(a), qAlpha(b), qAlpha(c)))
                return false;
        }
        return true;
    };
    const qsizetype last = colors.size() - 1;
    QGradientStops stops { { 0.0, QColor::fromRgba(colors.constFirst()) } };
    for (qsizetype from = 0; from < last;) {
        qsizetype to = from + 1;
        while (to < last && fits(from, to + 1))
            ++to;
        stops.append({ qreal(to) / last, QColor::fromRgba(colors.at(to)) });
        from = to;
    }
    return stops;
}

// The brush of a gradient overlay for a picture of the given size. box is the
// gradient's reference box in the coordinates of the picture. Slint measures a
// gradient by the picture alone, so scale, offset and the reference box go into
// the stops, and an off-centre radial or conic gradient names its centre. With
// under, an opaque colour, the stops are the overlay mixed into that colour.
QString slintOverlayGradient(const SlintOverlay &overlay, const QSizeF &picture, const QRectF &box,
                             const std::optional<QColor> &under)
{
    const qreal angle = qDegreesToRadians(overlay.angle);
    const QPointF direction(std::cos(angle), -std::sin(angle));
    const auto extent = [&direction](const QSizeF &size) {
        return qMax<qreal>(1e-6, qAbs(size.width() * direction.x()) + qAbs(size.height() * direction.y()));
    };
    const qreal length = extent(box.size()) * overlay.scale;
    const QPointF center = box.center() + QPointF(overlay.offset.x() * box.width(), overlay.offset.y() * box.height());
    const QPointF middle(picture.width() / 2, picture.height() / 2);
    const bool centered = qAbs(center.x() - middle.x()) < 0.01 && qAbs(center.y() - middle.y()) < 0.01;

    constexpr int LutSize = 1024;
    const QList<QRgb> lut = QtPsdGui::sampleGradientLut(overlay.spec, LutSize);
    const auto colorAt = [&](qreal t) {
        QRgb c = lut.at(qRound(qBound<qreal>(0, t, 1) * (LutSize - 1)));
        if (under)
            return slintMixColor(*under, QColor(c), qAlpha(c) / 255.0 * overlay.opacity).rgba();
        return qRgba(qRed(c), qGreen(c), qBlue(c), qRound(qAlpha(c) * overlay.opacity));
    };
    // position maps 0..1 along Slint's gradient to Photoshop's
    const auto stops = [&](auto position) {
        constexpr int Samples = 512;
        QList<QRgb> colors;
        for (int i = 0; i <= Samples; ++i)
            colors.append(colorAt(position(qreal(i) / Samples)));
        return slintOverlayStops(colors);
    };
    // Goes in front of the first stop
    const QString at = u" at %1 %2"_s.arg(slintLength(center.x()), slintLength(center.y()));

    if (overlay.type == "Rdl ") {
        // Out to the farthest corner, Slint's default radius
        const QPointF corner(qMax(center.x(), picture.width() - center.x()), qMax(center.y(), picture.height() - center.y()));
        const qreal radius = std::hypot(corner.x(), corner.y());
        QRadialGradient radial(middle, std::hypot(middle.x(), middle.y()));
        radial.setStops(stops([&](qreal s) { return s * radius / (length / 2); }));
        QString brush = slintGradientBrush(&radial, SlintGradientTarget::Background);
        if (!centered)
            brush.insert(brush.indexOf(u','), at);
        return brush;
    }
    if (overlay.type == "Angl") {
        // Photoshop and Slint sweep clockwise, a QConicalGradient does not
        QConicalGradient conical(middle, overlay.angle);
        conical.setStops(stops([](qreal s) { return 1 - s; }));
        QString brush = slintGradientBrush(&conical, SlintGradientTarget::Background);
        if (!centered)
            brush.insert(brush.indexOf(u','), at);
        return brush;
    }
    const qreal shift = QPointF::dotProduct(middle - center, direction);
    QLinearGradient linear(QPointF(), direction);
    linear.setStops(stops([&](qreal s) {
        const qreal along = ((s - 0.5) * extent(picture) + shift) / length;
        return overlay.type == "Rflc" ? 2 * qAbs(along) : along + 0.5;
    }));
    return slintGradientBrush(&linear, SlintGradientTarget::Background);
}

static bool slintHasPartialAlpha(const QImage &image)
{
    if (!image.hasAlphaChannel())
        return false;
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < argb.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        if (std::any_of(line, line + argb.width(), [](QRgb p) { return qAlpha(p) > 0 && qAlpha(p) < 255; }))
            return true;
    }
    return false;
}

// ---- Colour overlays with a blend mode -------------------------------------

static bool slintIsOpaque(const QImage &image);

// The layer's pixels as saveLayerImage() takes them, before scaling and masks
static QImage slintOverlaySource(const QPsdImageLayerItem *image)
{
    const QImage linked = image->linkedFile().type.isEmpty() ? QImage() : image->linkedImage();
    return (linked.isNull() ? image->image() : linked).convertToFormat(QImage::Format_ARGB32);
}

// The one colour of all pixels that are not fully transparent. No tolerance:
// a PSD stores straight colour, so a layer of one colour holds equal values
static std::optional<QColor> slintVisibleColor(const QImage &argb)
{
    std::optional<QRgb> color;
    for (int y = 0; y < argb.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x) {
            if (qAlpha(line[x]) == 0)
                continue;
            if (!color)
                color = line[x] | 0xff000000;
            else if (*color != (line[x] | 0xff000000))
                return std::nullopt;
        }
    }
    if (!color)
        return std::nullopt;
    return QColor(*color);
}

// Whether the Image of the layer is opaque all over the layer's rect
static bool slintIsOpaqueRectangle(const QPsdImageLayerItem *image, const QImage &source)
{
    if (image->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None
        || image->record().clipping() == QPsdLayerRecord::NonBase
        || !image->layerMask().isNull() || !slintIsOpaque(source)) {
        return false;
    }
    // image-fit: contain leaves bars for another aspect ratio
    if (image->imageFit() != QPsdImageLayerItem::Fit && image->imageFit() != QPsdImageLayerItem::Unspecified)
        return true;
    const QSizeF box = image->rect().size();
    const QSizeF fitted = QSizeF(source.size()).scaled(box, Qt::KeepAspectRatio);
    return box.width() - fitted.width() <= 0.5 && box.height() - fitted.height() <= 0.5;
}

// Makes the colour overlays with a blend mode drawable where one colour or a
// black or white veil gives Photoshop's result
static void slintResolveBlendOverlays(const QPsdImageLayerItem *image, QList<SlintOverlay> *overlays)
{
    if (std::all_of(overlays->cbegin(), overlays->cend(), [](const SlintOverlay &overlay) {
            return overlay.effect != SlintEffect::ColorOverlay || overlay.drawable;
        })) {
        return;
    }
    const auto header = image->record().imageData().header();
    // An overlay blends with the pixels alone only when the fill opacity does
    // not let the backdrop through them
    const bool interiorAsGroup = image->record().additionalLayerInformation().value("infx").value<quint8>() != 0;
    if (header.colorMode() != QPsdFileHeader::RGB || header.depth() == 32
        || (image->fillOpacity() < 1.0 && !interiorAsGroup)) {
        return;
    }
    const QImage source = slintOverlaySource(image);
    // The colour beneath the next overlay, while it is one colour. A pattern
    // overlay lies beneath all colour and gradient overlays
    std::optional<QColor> base;
    if (!slintLayerEffects(image).contains(SlintEffect::PatternOverlay))
        base = slintVisibleColor(source);
    std::optional<bool> rectangle;
    for (SlintOverlay &overlay : *overlays) {
        if (overlay.effect != SlintEffect::ColorOverlay) {
            base.reset();
            continue;
        }
        if (!overlay.color.isValid()) {
            base.reset();
        } else if (overlay.drawable) {
            if (overlay.opacity >= 1)
                base = overlay.color;
            else if (base)
                base = slintMixColor(*base, overlay.color, overlay.opacity);
        } else if (const auto mixed = base ? slintBlendOverColor(overlay.blendMode, *base, overlay.color, overlay.opacity)
                                           : std::nullopt) {
            base = mixed;
            overlay.color = *mixed;
            overlay.opacity = 1;
            overlay.drawable = true;
        } else {
            base.reset();
            // Grey g: Multiply x (1 - o (1 - g)) is black at o (1 - g),
            // Screen x + o g (1 - x) is white at o g, whatever x is
            const bool multiply = overlay.blendMode == QPsdBlend::Multiply;
            const QColor grey = overlay.color.toRgb();
            if ((!multiply && overlay.blendMode != QPsdBlend::Screen)
                || grey.red() != grey.green() || grey.green() != grey.blue()) {
                continue;
            }
            if (!rectangle)
                rectangle = slintIsOpaqueRectangle(image, source);
            if (!*rectangle)
                continue;
            overlay.opacity *= multiply ? 1 - grey.redF() : grey.redF();
            overlay.color = multiply ? QColor(Qt::black) : QColor(Qt::white);
            overlay.onRectangle = true;
            overlay.drawable = true;
        }
    }
}

} // namespace SlintExport

using namespace SlintExport;

QPsdExporterSlintPlugin::ImageOverlays::ImageOverlays(const QPsdAbstractLayerItem *item)
{
    // Without "Transparency Shapes Layer" overlays do not follow the alpha
    if (!item->transparencyShapesLayer())
        return;
    auto overlays = slintOverlays(item);
    if (item->type() == QPsdAbstractLayerItem::Image)
        slintResolveBlendOverlays(static_cast<const QPsdImageLayerItem *>(item), &overlays);
    // What an opaque overlay hides needs no element
    const auto hiding = std::find_if(overlays.crbegin(), overlays.crend(), [](const SlintOverlay &overlay) {
        return overlay.drawable && overlay.hidesPixels();
    });
    const qsizetype first = overlays.size() - 1 - std::distance(overlays.crbegin(), hiding); // -1: none hides
    bool colorMissing = false;
    bool gradientMissing = false;
    for (qsizetype i = 0; i < overlays.size(); ++i) {
        const SlintOverlay &overlay = overlays.at(i);
        const bool isColor = overlay.effect == SlintEffect::ColorOverlay;
        (isColor ? color : gradient) = true;
        if (i < first)
            continue;
        if (overlay.drawable)
            drawn.append(overlay);
        else
            (isColor ? colorMissing : gradientMissing) = true;
    }
    color = color && !colorMissing;
    gradient = gradient && !gradientMissing;
}

// Draws the overlays on element, the Image of the layer. name is its file, which
// has the layer's pixels without the fill opacity.
void QPsdExporterSlintPlugin::outputImageOverlays(const QPsdImageLayerItem *image, const ImageOverlays &overlays,
                                                  const std::optional<Element> &pattern, const QString &name,
                                                  Element *element) const
{
    drawn.colorOverlay = overlays.color;
    drawn.gradientOverlay = overlays.gradient;
    if (overlays.drawn.isEmpty() && !pattern)
        return;

    // The picture inside the element (image-fit: contain), which a gradient spans
    const QImage pixels(dir.filePath("images/"_L1 + name));
    const QSizeF size(image->rect().width() * horizontalScale, image->rect().height() * verticalScale);
    const QSizeF picture = pixels.isNull() ? size : QSizeF(pixels.size()).scaled(size, Qt::KeepAspectRatio);
    const QPointF topLeft((size.width() - picture.width()) / 2, (size.height() - picture.height()) / 2);

    // Photoshop's fill opacity fades the pixels only, unless "Blend Interior
    // Effects as Group" is on (infx)
    const auto info = image->record().additionalLayerInformation();
    const qreal fill = image->fillOpacity();
    const bool interiorAsGroup = info.value("infx").value<quint8>() != 0;
    // The layer opacity of a stroked layer is on the Rectangle that holds the
    // Image and the stroke (outputImage)
    const auto *border = image->border();
    const bool stroked = border && border->isEnable();
    const qreal opacity = (stroked ? 1.0 : image->opacity()) * (interiorAsGroup ? fill : 1.0);
    element->properties.remove("opacity");
    if (opacity < 1.0)
        element->properties.insert("opacity", opacity);

    // Further images fill the element
    Element layer = *element;
    layer.id.clear();
    layer.properties.remove("opacity");
    layer.properties.insert("x", slintLength(0));
    layer.properties.insert("y", slintLength(0));
    layer.properties.insert("width", u"parent.width"_s);
    layer.properties.insert("height", u"parent.height"_s);

    const bool pixelsHidden = !overlays.drawn.isEmpty() && overlays.drawn.constFirst().hidesPixels();
    if (!pixelsHidden && !interiorAsGroup && fill < 1.0) {
        // The pixels need an opacity of their own
        Element pixelImage = layer;
        pixelImage.properties.insert("opacity", fill);
        Element group;
        group.type = "Rectangle";
        group.id = element->id;
        for (const char *key : { "x", "y", "width", "height", "opacity" }) {
            if (element->properties.contains(QLatin1StringView(key)))
                group.properties.insert(QLatin1StringView(key), element->properties.value(QLatin1StringView(key)));
        }
        group.children.append(pixelImage);
        *element = group;
    }

    if (pattern)
        element->children.append(*pattern);

    const bool partialAlpha = slintHasPartialAlpha(pixels);
    for (qsizetype i = 0; i < overlays.drawn.size(); ++i) {
        const SlintOverlay &overlay = overlays.drawn.at(i);
        QString brush;
        if (overlay.effect == SlintEffect::ColorOverlay) {
            QColor color = overlay.color;
            color.setAlphaF(overlay.opacity);
            brush = colorToSlint(color);
        } else {
            QRectF box(QPointF(), size);
            if (!overlay.alignWithLayer && !canvasSize().isEmpty()) {
                box = QRectF(-image->rect().x() * horizontalScale, -image->rect().y() * verticalScale,
                             canvasSize().width() * horizontalScale, canvasSize().height() * verticalScale);
            }
            brush = slintOverlayGradient(overlay, picture, box.translated(-topLeft));
        }
        if (i == 0 && pixelsHidden) {
            element->properties.insert("colorize", brush);
            continue;
        }
        Element top = layer;
        top.properties.insert("colorize", brush);
        if (overlay.onRectangle) {
            top = Element();
            top.type = "Rectangle";
            for (const char *key : { "x", "y", "width", "height" })
                top.properties.insert(QLatin1StringView(key), layer.properties.value(QLatin1StringView(key)));
            top.properties.insert("background", brush);
        }
        element->children.append(top);
        // Photoshop mixes the overlay into the pixels before it applies their
        // alpha; two images on top of each other cover more where it is partial
        if (partialAlpha)
            reportUnsupported(image, slintEffectName(overlay.effect) + u" exact mix on partly transparent pixels"_s);
    }
}

// ---- Shadows and glows of image layers ---------------------------------------
// Slint draws box shadows only: drop-shadow-* and inner-shadow-* of a Rectangle.
// They are the shadows and glows of a layer whose pixels are an opaque
// rectangle. An image layer of any other alpha shape keeps the effects reported
// (reportOmissions).
//
// Photoshop blurs the edge of the layer with a tent of half-width "size":
// size - x pixels outside the edge the alpha is (size - x)^2 / (2 size^2). The
// merged images of psd-zoo effect/drop_shadow, drop_shadow_knockout,
// inner_shadow and combined_3 follow it within 2%. Slint blurs with a Gaussian
// of sigma = blur / 2; the closest one has sigma = 0.426 size (RMS 0.005).
//
// A glow divides that alpha by its range and clamps it to 1 (inner_glow: range
// 50%, twice the tent). The closest Gaussian moves the edge outwards by
// size (1 - sqrt(range)) and narrows to sigma = 0.426 size range^0.65
// (RMS 0.02 or less for ranges of 1 to 100%).
//
// Spread and choke move the edge by size * spread and blur by the rest of the
// size, as Photoshop documents them; no psd-zoo composite shows either.
//
// The FemtoVG and Skia renderers draw both properties. The software renderer of
// Slint 1.19 (slint-viewer --backend winit-software, MCUs) draws no
// inner-shadow-*: inner shadows and inner glows are missing there.

namespace SlintExport {

using SlintDescriptorData = QHash<QByteArray, QVariant>;

qreal slintEffectNumber(const SlintDescriptorData &data, const QByteArray &key, qreal defaultValue)
{
    const QVariant v = data.value(key);
    if (v.metaType() == QMetaType::fromType<QPsdUnitFloat>())
        return v.value<QPsdUnitFloat>().value();
    bool ok = false;
    const qreal number = v.toDouble(&ok);
    return ok && std::isfinite(number) ? number : defaultValue;
}

std::optional<QColor> slintEffectColor(const QVariant &color)
{
    const auto descriptor = color.value<QPsdDescriptor>();
    const auto data = descriptor.data();
    if (descriptor.classID() == "Grsc")
        return QColor::fromHsvF(0, 0, 1 - qBound(0.0, slintEffectNumber(data, "Gry ", 0) / 100, 1.0)).toRgb();
    if (descriptor.classID() != "RGBC")
        return std::nullopt;
    return QColor::fromRgbF(qBound(0.0, slintEffectNumber(data, "Rd  ", 0) / 255, 1.0),
                            qBound(0.0, slintEffectNumber(data, "Grn ", 0) / 255, 1.0),
                            qBound(0.0, slintEffectNumber(data, "Bl  ", 0) / 255, 1.0));
}

// Is a contour (TrnS, MpgS of a satin) the linear default
bool slintLinearContour(const QVariant &contour)
{
    const auto points = contour.value<QPsdDescriptor>().data().value("Crv ").toList();
    return std::all_of(points.cbegin(), points.cend(), [](const QVariant &point) {
        const auto p = point.value<QPsdDescriptor>().data();
        return qAbs(slintEffectNumber(p, "Hrzn", 0) - slintEffectNumber(p, "Vrtc", 0)) <= 0.5;
    });
}

// The enabled shadows and glows of a layer (lmfx, else lfx2), bottom-most first
QList<SlintShadow> slintShadows(const QPsdAbstractLayerItem *item, qreal globalLightAngle)
{
    QList<SlintShadow> ret;
    const auto info = item->record().additionalLayerInformation();
    const QVariant block = info.contains("lmfx") ? info.value("lmfx") : info.value("lfx2");
    const auto fx = block.value<QPsdDescriptor>().data();
    // Photoshop's stacking order; the "Multi" lists hold the top-most first
    const struct {
        SlintEffect effect;
        const char *single;
        const char *multi;
    } kinds[] = {
        { SlintEffect::DropShadow, "DrSh", "dropShadowMulti" },
        { SlintEffect::OuterGlow, "OrGl", nullptr },
        { SlintEffect::InnerGlow, "IrGl", nullptr },
        { SlintEffect::InnerShadow, "IrSh", "innerShadowMulti" },
    };
    for (const auto &kind : kinds) {
        QVariantList entries;
        if (kind.multi)
            entries = fx.value(kind.multi).toList();
        if (entries.isEmpty() && fx.contains(kind.single))
            entries.append(fx.value(kind.single));
        std::reverse(entries.begin(), entries.end());
        const bool glow = kind.effect == SlintEffect::OuterGlow || kind.effect == SlintEffect::InnerGlow;
        for (const QVariant &entry : std::as_const(entries)) {
            const auto data = entry.value<QPsdDescriptor>().data();
            // The default matches slintLayerEffects()
            if (!data.value("enab", kind.effect == SlintEffect::DropShadow).toBool())
                continue;
            SlintShadow s;
            s.effect = kind.effect;
            // A gradient glow has no colour
            const auto color = slintEffectColor(data.value("Clr "));
            s.color = color.value_or(QColor());
            s.drawable = color.has_value();
            s.blendMode = QPsdBlend::from(data.value("Md  ").value<QPsdEnum>().value());
            s.opacity = qBound(0.0, slintEffectNumber(data, "Opct", 100) / 100, 1.0);
            s.size = qBound(0.0, slintEffectNumber(data, "blur", 0), 250.0);
            s.spread = qBound(0.0, slintEffectNumber(data, "Ckmt", 0) / 100, 1.0);
            if (glow) {
                s.range = qBound(0.01, slintEffectNumber(data, "Inpr", 50) / 100, 1.0);
                if (data.value("GlwT").value<QPsdEnum>().value() == "PrBL")
                    s.omitted.append(u"technique Precise"_s);
                if (slintEffectNumber(data, "ShdN", 0) > 0)
                    s.omitted.append(u"jitter"_s);
            } else {
                const qreal angle = qDegreesToRadians(data.value("uglg", false).toBool()
                                                          ? globalLightAngle
                                                          : slintEffectNumber(data, "lagl", 120));
                const qreal distance = qBound(0.0, slintEffectNumber(data, "Dstn", 0), 30000.0);
                s.offset = QPointF(-std::cos(angle), std::sin(angle)) * distance;
            }
            if (slintEffectNumber(data, "Nose", 0) > 0)
                s.omitted.append(u"noise"_s);
            if (!slintLinearContour(data.value("TrnS")))
                s.omitted.append(u"contour"_s);
            if (s.effect == SlintEffect::InnerGlow) {
                // Only the plain blur is Photoshop's; the edge glow comes close
                // with these, the centre glow has no form for them
                if (s.spread > 0)
                    s.omitted.append(u"choke"_s);
                if (s.range < 1)
                    s.omitted.append(u"range"_s);
                s.center = data.value("glwS").value<QPsdEnum>().value() == "SrcC";
                s.drawable = s.drawable && (!s.center || s.omitted.isEmpty());
            }
            ret.append(s);
        }
    }
    return ret;
}

// The colour of all pixels of rect, when they are opaque and the same
static std::optional<QColor> slintUniformColor(const QImage &image, const QRect &rect)
{
    if (image.isNull() || rect.isEmpty() || !image.rect().contains(rect))
        return std::nullopt;
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    const QRgb first = argb.pixel(rect.topLeft());
    if (qAlpha(first) != 255)
        return std::nullopt;
    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        if (std::any_of(line + rect.left(), line + rect.right() + 1, [first](QRgb p) { return p != first; }))
            return std::nullopt;
    }
    return QColor(first);
}

static bool slintIsOpaque(const QImage &image)
{
    if (image.isNull())
        return false;
    if (!image.hasAlphaChannel())
        return true;
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < argb.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        if (std::any_of(line, line + argb.width(), [](QRgb p) { return qAlpha(p) != 255; }))
            return false;
    }
    return true;
}

// The colour that drawn with Normal blending gives what the shadow gives with
// its own blend mode. Multiply in black and Screen in white are the same as
// Normal over anything; other colours need the one colour they blend with,
// where Photoshop's mix of backdrop and blend result is again a Normal blend.
std::optional<QColor> slintNormalColor(const SlintShadow &s, const std::optional<QColor> &backdrop)
{
    if (slintIsPlainBlend(s.blendMode))
        return s.color;
    if (s.blendMode == QPsdBlend::Multiply) {
        if (s.color == QColor(Qt::black))
            return s.color;
        if (backdrop)
            return QColor::fromRgbF(backdrop->redF() * s.color.redF(), backdrop->greenF() * s.color.greenF(),
                                    backdrop->blueF() * s.color.blueF());
    } else if (s.blendMode == QPsdBlend::Screen) {
        if (s.color == QColor(Qt::white))
            return s.color;
        const auto screen = [](qreal b, qreal c) { return qBound(0.0, b + c - b * c, 1.0); };
        if (backdrop)
            return QColor::fromRgbF(screen(backdrop->redF(), s.color.redF()),
                                    screen(backdrop->greenF(), s.color.greenF()),
                                    screen(backdrop->blueF(), s.color.blueF()));
    } else if (s.effect == SlintEffect::InnerGlow && backdrop) {
        return slintEffectBlend(s.blendMode, *backdrop, s.color);
    }
    return std::nullopt;
}

} // namespace SlintExport

QList<SlintEffect> QPsdExporterSlintPlugin::slintLayerEffects(const QPsdAbstractLayerItem *item) const
{
    auto effects = SlintExport::slintLayerEffects(item);
    effects.removeIf([this](SlintEffect e) { return drawn.imageEffects.contains(e); });
    return effects;
}

// Puts element, the output of an image layer, in a Rectangle of the layer's
// rect, between the Rectangles that draw its shadows and glows. Does nothing
// when there are none to draw.
void QPsdExporterSlintPlugin::outputImageShadows(const QModelIndex &imageIndex, const QString &imageName,
                                                 Element *element) const
{
    const auto *item = model()->layerItem(imageIndex);
    const auto *gui = model()->guiLayerTreeItemModel();
    const auto shadows = slintShadows(item, gui->globalLightAngle());
    const auto effects = SlintExport::slintLayerEffects(item);
    const bool satinEnabled = effects.contains(SlintEffect::Satin);
    const bool bevelEnabled = effects.contains(SlintEffect::BevelEmboss);
    if (!satinEnabled && !bevelEnabled && (shadows.isEmpty() || !effects.contains(shadows.constFirst().effect)))
        return; // no effects, or all of them switched off

    // The effects follow the layer's alpha: it has to be the whole rect. A
    // vector mask, a clipping mask and "Transparency Shapes Layer" off give
    // them another shape
    if (item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None
        || item->record().clipping() == QPsdLayerRecord::NonBase
        || !item->transparencyShapesLayer() || item->fillOpacity() < 1.0) {
        return;
    }
    // The saved image has the layer mask applied. A linked image of another
    // aspect ratio than the rect leaves bars (image-fit: contain)
    const QImage pixels(QDir(dir).filePath("images/"_L1 + imageName));
    const QSizeF box(item->rect().width() * horizontalScale, item->rect().height() * verticalScale);
    if (box.isEmpty() || !slintIsOpaque(pixels))
        return;
    const QSizeF fitted = QSizeF(pixels.size()).scaled(box, Qt::KeepAspectRatio);
    if (box.width() - fitted.width() > 0.5 || box.height() - fitted.height() > 0.5)
        return;

    const bool rgb = gui->colorMode() == QPsdFileHeader::RGB;
    // What an inner effect blends with: the pixels, unless an effect that is
    // drawn between them changes the colour
    std::optional<QColor> inside;
    if (rgb && !effects.contains(SlintEffect::ColorOverlay) && !effects.contains(SlintEffect::GradientOverlay)
        && !effects.contains(SlintEffect::PatternOverlay)) {
        inside = slintUniformColor(pixels, pixels.rect());
    }
    // How far the part of the Image an inside stroke leaves visible lies inside
    // the layer's rect
    const auto *border = drawn.stroke ? item->border() : nullptr;
    const qreal inset = border && border->position() == QPsdBorder::Inner ? border->size() : 0;
    bool satinCorners = false;
    auto satin = satinEnabled ? satinElement(item, inside, inset, &satinCorners) : std::nullopt;
    if (satinEnabled)
        inside.reset();
    // What an outer effect blends with: the first layer below that reaches
    // into the effect's area, if it is an unmodified image of one colour there
    const auto backdrop = [&](const SlintShadow &s) -> std::optional<QColor> {
        if (!rgb)
            return std::nullopt;
        const int reach = qCeil(s.size);
        const QRect area = item->rect().translated(s.offset.toPoint())
                               .adjusted(-reach, -reach, reach, reach)
                               .intersected(QRect(QPoint(0, 0), gui->size()));
        for (int row = imageIndex.row() + 1; row < model()->rowCount(imageIndex.parent()); ++row) {
            const QModelIndex index = model()->index(row, 0, imageIndex.parent());
            const auto *below = model()->layerItem(index);
            if (!below || below->type() != QPsdAbstractLayerItem::Image)
                return std::nullopt;
            if (!below->isVisible() || !model()->layerHint(index).visible)
                continue;
            if (!SlintExport::slintLayerEffects(below).isEmpty())
                return std::nullopt;
            if (!below->rect().intersects(area))
                continue;
            if (!slintIsPlainBlend(below->record().blendMode()) || below->opacity() < 1.0
                || below->fillOpacity() < 1.0 || !below->layerMask().isNull()
                || below->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None
                || below->record().clipping() == QPsdLayerRecord::NonBase) {
                return std::nullopt;
            }
            return slintUniformColor(below->image(), area.translated(-below->rect().topLeft()));
        }
        return std::nullopt;
    };

    // The colours to draw with; an effect kind is drawn whole or not at all
    QList<QColor> colors;
    QList<SlintEffect> undrawn;
    bool covered[2] = { false, false }; // [inner]: an effect below changes the backdrop
    for (const SlintShadow &s : shadows) {
        std::optional<QColor> color;
        if (s.drawable) {
            const auto below = covered[s.inner()] ? std::nullopt : (s.inner() ? inside : backdrop(s));
            color = slintNormalColor(s, below);
        }
        covered[s.inner()] = true;
        if (!color && !undrawn.contains(s.effect))
            undrawn.append(s.effect);
        colors.append(color.value_or(QColor()));
    }
    // No Photoshop file shows how a stroke over the edge and a bevel combine
    QStringList bevelOmitted;
    const bool strokeOverEdge = border && border->position() != QPsdBorder::Outer;
    const auto bevel = bevelEnabled && !strokeOverEdge ? bevelElements(item, &bevelOmitted) : QList<Element>();
    if (!satin && bevel.isEmpty() && std::all_of(shadows.cbegin(), shadows.cend(),
                    [&](const SlintShadow &s) { return undrawn.contains(s.effect); })) {
        return;
    }

    // The layer's opacity applies to the layer with its effects as a whole.
    // With a stroke, element is the bordered Rectangle and the Image its child
    Element group;
    group.type = "Rectangle";
    outputRect(computeBaseRect(imageIndex), &group);
    if (element->properties.contains("opacity"))
        group.properties.insert("opacity", element->properties.take("opacity"));
    // (an Image can have children of its own, see outputImageOverlays())
    Element *image = drawn.stroke ? &element->children.first() : element;
    image->properties.remove("opacity");
    // An exported id names the whole
    group.id = std::exchange(image->id, QString());
    const qreal outset = !border ? 0
        : border->position() == QPsdBorder::Outer ? border->size()
        : border->position() == QPsdBorder::Center ? border->size() / 2.0 : 0;
    element->properties.insert("x", slintLength(-outset * horizontalScale));
    element->properties.insert("y", slintLength(-outset * verticalScale));
    // Sizes follow the group, whose size an export hint can make a property
    const auto less = [](const QString &size, qreal length) {
        return length > 0 ? size + " - "_L1 + slintLength(length) : size;
    };
    if (!border) {
        element->properties.insert("width", u"parent.width"_s);
        element->properties.insert("height", u"parent.height"_s);
    }

    // Over the visible part of the Image
    const auto place = [&](Element *rect) {
        rect->properties.insert("x", slintLength(inset * horizontalScale));
        rect->properties.insert("y", slintLength(inset * verticalScale));
        rect->properties.insert("width", less(u"parent.width"_s, 2 * inset * horizontalScale));
        rect->properties.insert("height", less(u"parent.height"_s, 2 * inset * verticalScale));
    };

    QList<Element> onTop;
    if (satin) {
        drawn.imageEffects.append(SlintEffect::Satin);
        if (satinCorners)
            reportUnsupported(item, u"satin effect corners"_s);
        place(&*satin);
        onTop.append(*satin);
    }
    for (qsizetype i = 0; i < shadows.size(); ++i) {
        const SlintShadow &s = shadows.at(i);
        if (undrawn.contains(s.effect))
            continue;
        if (!drawn.imageEffects.contains(s.effect))
            drawn.imageEffects.append(s.effect);
        for (const QString &attribute : s.omitted)
            reportUnsupported(item, slintEffectName(s.effect) + u' ' + attribute);

        QColor color = colors.at(i);
        color.setAlphaF(s.opacity);
        if (s.center) {
            Element rect = centerGlowElement(color, s.size, inset);
            place(&rect);
            onTop.append(rect);
            continue;
        }
        Element rect;
        rect.type = "Rectangle";
        place(&rect);
        const QString prefix = s.inner() ? u"inner-shadow-"_s : u"drop-shadow-"_s;
        rect.properties.insert(prefix + "color"_L1, colorToSlint(color));
        rect.properties.insert(prefix + "offset-x"_L1, slintLength(s.offset.x() * horizontalScale));
        rect.properties.insert(prefix + "offset-y"_L1, slintLength(s.offset.y() * verticalScale));
        rect.properties.insert(prefix + "blur"_L1, slintLength(s.blur() * unitScale));
        // The shadow of a Rectangle inside an inner stroke starts at the
        // layer's edge, not at its own
        const qreal grow = s.inner() ? s.grow() - inset : s.grow() + inset;
        rect.properties.insert(prefix + "spread"_L1, slintLength(grow * unitScale));
        if (s.inner()) {
            rect.properties.insert("background", "transparent");
            onTop.append(rect);
        } else {
            // Slint takes the drop shadow from the background; the opaque
            // image hides the background itself
            rect.properties.insert("background", colorToSlint(colors.at(i)));
            group.children.append(rect);
        }
    }
    if (!bevel.isEmpty()) {
        drawn.imageEffects.append(SlintEffect::BevelEmboss);
        for (const QString &attribute : std::as_const(bevelOmitted))
            reportUnsupported(item, slintEffectName(SlintEffect::BevelEmboss) + u' ' + attribute);
        onTop.append(bevel);
    }
    group.children.append(*element);
    group.children.append(onTop);
    *element = group;
}

bool QPsdExporterSlintPlugin::outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const
{
    const auto *image = dynamic_cast<const QPsdImageLayerItem *>(model()->layerItem(imageIndex));
    // A layer whose image an export hint asks for has its effects in the image
    const auto overlays = isMergedSourceLayer(image) ? std::nullopt : std::make_optional<ImageOverlays>(image);
    std::optional<Element> pattern;
    if (overlays && SlintExport::slintLayerEffects(image).contains(SlintEffect::PatternOverlay)) {
        // Below an opaque overlay nothing of it is missing
        const bool hidden = !overlays->drawn.isEmpty() && overlays->drawn.constFirst().hidesPixels();
        if (!hidden && slintIsOpaqueRectangle(image, slintOverlaySource(image)))
            pattern = patternOverlayElement(image, QRectF(QPointF(), QSizeF(image->rect().size())), false);
        if (hidden || pattern)
            drawn.imageEffects.append(SlintEffect::PatternOverlay);
    }
    const bool hasOverlays = overlays && (!overlays->drawn.isEmpty() || pattern);
    imageStore = QPsdImageStore(dir, "images"_L1);
    QString name;
    if (hasOverlays) {
        // The overlays take their shape from the file, so the fill opacity,
        // which does not fade them, stays out of it (outputImageOverlays)
        auto *item = const_cast<QPsdImageLayerItem *>(image);
        const auto restore = qScopeGuard([item, fill = image->fillOpacity()] { item->setFillOpacity(fill); });
        item->setFillOpacity(1.0);
        // The gradient overlay is drawn here or reported by reportOmissions
        name = saveLayerImage(image, LayerImageEffects::OmitInnerEffectsAndGradientOverlayDrawnNatively);
    } else {
        // The inner glow and the satin are drawn by outputImageShadows() or
        // reported by reportOmissions()
        name = saveLayerImage(image, LayerImageEffects::OmitInnerEffectsDrawnNatively);
    }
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

    if (overlays)
        outputImageOverlays(image, *overlays, pattern, name, element);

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
        // The layer's opacity applies to the pixels and the stroke as one
        // group. The fill opacity fades the pixels only: the saved image has it
        // already, or the elements of the overlays do
        wrapper.properties.remove("opacity");
        if (image->opacity() < 1.0)
            wrapper.properties.insert("opacity", image->opacity());
        if (!hasOverlays)
            element->properties.remove("opacity");
        // The Rectangle that has the border: the wrapper, whose own border lies
        // below its children, or for an inside stroke one above the Image
        Element above;
        Element *stroke = &wrapper;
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
            // Wrapper and image at the original size, the border over the image
            element->properties.insert("x", slintLength(0));
            element->properties.insert("y", slintLength(0));
            above.type = "Rectangle";
            above.properties.insert("width", u"parent.width"_s);
            above.properties.insert("height", u"parent.height"_s);
            stroke = &above;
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
        stroke->properties.insert("border-width", slintLength(bw));
        stroke->properties.insert("border-color", colorToSlint(border->color()));
        stroke->properties.insert("background", "transparent");
        wrapper.children.append(*element);
        if (stroke == &above)
            wrapper.children.append(above);
        *element = wrapper;
    }
    outputImageShadows(imageIndex, name, element);

    return true;
}

QT_END_NAMESPACE
