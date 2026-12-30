// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtPsdGui/QPsdBorder>

#include <QtCore/QScopeGuard>
#include <QtCore/QtMath>
#include <QtGui/QImage>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdGui/qpsdgradientsampler.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>

QT_BEGIN_NAMESPACE

// ---- Colour and gradient overlays of image layers ----------------------------
// The colorize property of an Image paints a colour or a gradient in the shape
// of the image's alpha, which is what an overlay with Normal blending does. The
// layer's own Image is colorized by an opaque overlay, which hides the pixels;
// a translucent one is a second Image of the same file on top. The file holds
// the layer's own pixels, no overlay is painted into it.

namespace SlintExport {

// One enabled colour or gradient overlay of a layer
struct SlintOverlay {
    SlintEffect effect = SlintEffect::ColorOverlay;
    bool drawable = false;
    qreal opacity = 1;
    QColor color; // colour overlay
    // Gradient overlay, as QPsdAbstractLayerItem::gradientOverlayImage() has it
    QtPsdGui::GradientSpec spec;
    QByteArray type = "Lnr ";
    qreal angle = 90;           // degrees, counterclockwise from the right
    qreal scale = 1;
    QPointF offset;             // fractions of the reference box
    bool alignWithLayer = true; // the reference box: the layer, or the canvas

    bool hidesPixels() const
    {
        return opacity >= 1 && (effect == SlintEffect::ColorOverlay
            || std::all_of(spec.alphaStops.cbegin(), spec.alphaStops.cend(),
                           [](const auto &stop) { return stop.opacity >= 1; }));
    }
};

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
    ret.opacity = qBound(0.0, effect.opacity(), 1.0);
    ret.drawable = ret.color.isValid() && slintOverlayBlendsNormally(effect.blendMode(), ret.color);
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
    ret.drawable = ret.color.isValid()
        && slintOverlayBlendsNormally(QPsdBlend::from(data.value("Md  ").value<QPsdEnum>().value()), ret.color);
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
// the stops, and an off-centre radial or conic gradient names its centre.
static QString slintOverlayGradient(const SlintOverlay &overlay, const QSizeF &picture, const QRectF &box)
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

} // namespace SlintExport

using namespace SlintExport;

struct QPsdExporterSlintPlugin::ImageOverlays {
    QList<SlintOverlay> drawn; // bottom-most first
    bool color = false;        // the colour overlays are drawn, all of them
    bool gradient = false;     // the gradient overlays are drawn, all of them

    explicit ImageOverlays(const QPsdAbstractLayerItem *item)
    {
        // Without "Transparency Shapes Layer" overlays do not follow the alpha
        if (!item->transparencyShapesLayer())
            return;
        const auto overlays = slintOverlays(item);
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
};

// Draws the overlays on element, the Image of the layer. name is its file, which
// has the layer's pixels without the fill opacity.
void QPsdExporterSlintPlugin::outputImageOverlays(const QPsdImageLayerItem *image, const ImageOverlays &overlays, const QString &name,
                                                  Element *element) const
{
    drawn.colorOverlay = overlays.color;
    drawn.gradientOverlay = overlays.gradient;
    if (overlays.drawn.isEmpty())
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
    const qreal opacity = image->opacity() * (interiorAsGroup ? fill : 1.0);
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

    const bool pixelsHidden = overlays.drawn.constFirst().hidesPixels();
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
        element->children.append(top);
        // Photoshop mixes the overlay into the pixels before it applies their
        // alpha; two images on top of each other cover more where it is partial
        if (partialAlpha)
            reportUnsupported(image, slintEffectName(overlay.effect) + u" exact mix on partly transparent pixels"_s);
    }
}

bool QPsdExporterSlintPlugin::outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const
{
    const auto *image = dynamic_cast<const QPsdImageLayerItem *>(model()->layerItem(imageIndex));
    imageStore = QPsdImageStore(dir, "images"_L1);
    // A layer whose image an export hint asks for has its effects in the image
    const auto overlays = isMergedSourceLayer(image) ? std::nullopt : std::make_optional<ImageOverlays>(image);
    QString name;
    if (overlays && !overlays->drawn.isEmpty()) {
        // The overlays take their shape from the file, so the fill opacity,
        // which does not fade them, stays out of it (outputImageOverlays)
        auto *item = const_cast<QPsdImageLayerItem *>(image);
        const auto restore = qScopeGuard([item, fill = image->fillOpacity()] { item->setFillOpacity(fill); });
        item->setFillOpacity(1.0);
        // The gradient overlay is drawn here or reported by reportOmissions
        name = saveLayerImage(image, LayerImageEffects::OmitInnerEffectsAndGradientOverlayDrawnNatively);
    } else {
        name = saveLayerImage(image);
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
        outputImageOverlays(image, *overlays, name, element);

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
        wrapper.properties.insert("border-color", colorToSlint(border->color()));
        wrapper.properties.insert("background", "transparent");
        wrapper.children.append(*element);
        *element = wrapper;
    }

    return true;
}

QT_END_NAMESPACE
