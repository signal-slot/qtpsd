// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtCore/QDir>
#include <QtCore/QtMath>

#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdUnitFloat>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>

#include <algorithm>
#include <cmath>
#include <utility>

QT_BEGIN_NAMESPACE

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

struct SlintShadow {
    SlintEffect effect = SlintEffect::DropShadow;
    QColor color;
    QPsdBlend::Mode blendMode = QPsdBlend::Normal;
    qreal opacity = 1;
    QPointF offset;         // layer pixels
    qreal size = 0;
    qreal spread = 0;       // spread or choke, 0-1
    qreal range = 1;        // glows, 0-1
    bool drawable = true;   // false: a centre-source or gradient glow
    QStringList omitted;    // attributes a box shadow has no form for

    bool inner() const { return effect == SlintEffect::InnerShadow || effect == SlintEffect::InnerGlow; }
    qreal blur() const { return 2 * 0.426 * size * (1 - spread) * std::pow(range, 0.65); }
    qreal grow() const { return size * spread + size * (1 - spread) * (1 - std::sqrt(range)); }
};

using SlintDescriptorData = QHash<QByteArray, QVariant>;

static qreal slintEffectNumber(const SlintDescriptorData &data, const QByteArray &key, qreal defaultValue)
{
    const QVariant v = data.value(key);
    if (v.metaType() == QMetaType::fromType<QPsdUnitFloat>())
        return v.value<QPsdUnitFloat>().value();
    bool ok = false;
    const qreal number = v.toDouble(&ok);
    return ok && std::isfinite(number) ? number : defaultValue;
}

// Is a contour (TrnS) the linear default
static bool slintLinearContour(const QVariant &contour)
{
    const auto points = contour.value<QPsdDescriptor>().data().value("Crv ").toList();
    return std::all_of(points.cbegin(), points.cend(), [](const QVariant &point) {
        const auto p = point.value<QPsdDescriptor>().data();
        return qAbs(slintEffectNumber(p, "Hrzn", 0) - slintEffectNumber(p, "Vrtc", 0)) <= 0.5;
    });
}

// The enabled shadows and glows of a layer (lmfx, else lfx2), bottom-most first
static QList<SlintShadow> slintShadows(const QPsdAbstractLayerItem *item, qreal globalLightAngle)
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
            const auto color = data.value("Clr ").value<QPsdDescriptor>();
            const auto rgb = color.data();
            s.color = QColor::fromRgbF(qBound(0.0, slintEffectNumber(rgb, "Rd  ", 0) / 255, 1.0),
                                       qBound(0.0, slintEffectNumber(rgb, "Grn ", 0) / 255, 1.0),
                                       qBound(0.0, slintEffectNumber(rgb, "Bl  ", 0) / 255, 1.0));
            const bool gray = color.classID() == "Grsc";
            if (gray)
                s.color = QColor::fromHsvF(0, 0, 1 - qBound(0.0, slintEffectNumber(rgb, "Gry ", 0) / 100, 1.0)).toRgb();
            // A gradient glow has no colour; CMYK and Lab colours need the
            // document's profile
            s.drawable = (gray || color.classID() == "RGBC")
                && data.value("glwS").value<QPsdEnum>().value() != "SrcC";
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
static std::optional<QColor> slintNormalColor(const SlintShadow &s, const std::optional<QColor> &backdrop)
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
    }
    return std::nullopt;
}

} // namespace SlintExport

using namespace SlintExport;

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
    if (shadows.isEmpty() || !SlintExport::slintLayerEffects(item).contains(shadows.constFirst().effect))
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
    const auto effects = SlintExport::slintLayerEffects(item);
    if (rgb && !effects.contains(SlintEffect::ColorOverlay) && !effects.contains(SlintEffect::GradientOverlay)
        && !effects.contains(SlintEffect::PatternOverlay) && !effects.contains(SlintEffect::Satin)) {
        inside = slintUniformColor(pixels, pixels.rect());
    }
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
    if (std::all_of(shadows.cbegin(), shadows.cend(),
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
    Element *image = element->children.isEmpty() ? element : &element->children.first();
    image->properties.remove("opacity");
    // An exported id names the whole
    group.id = std::exchange(image->id, QString());
    const auto *border = element == image ? nullptr : item->border();
    const qreal outset = !border ? 0
        : border->position() == QPsdBorder::Outer ? border->size()
        : border->position() == QPsdBorder::Center ? border->size() / 2.0 : 0;
    // How far the visible Image lies inside the layer's rect
    const qreal inset = border && border->position() == QPsdBorder::Inner ? border->size() : 0;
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

    QList<Element> onTop;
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
        Element rect;
        rect.type = "Rectangle";
        rect.properties.insert("x", slintLength(inset * horizontalScale));
        rect.properties.insert("y", slintLength(inset * verticalScale));
        rect.properties.insert("width", less(u"parent.width"_s, 2 * inset * horizontalScale));
        rect.properties.insert("height", less(u"parent.height"_s, 2 * inset * verticalScale));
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
    group.children.append(*element);
    group.children.append(onTop);
    *element = group;
}

bool QPsdExporterSlintPlugin::outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const
{
    const auto *image = dynamic_cast<const QPsdImageLayerItem *>(model()->layerItem(imageIndex));
    imageStore = QPsdImageStore(dir, "images"_L1);
    // The inner glow is drawn by outputImageShadows() or reported by
    // reportOmissions()
    QString name = saveLayerImage(image, LayerImageEffects::OmitEffectsCallerReportsInnerGlow);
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
        wrapper.properties.insert("border-color", colorToSlint(border->color()));
        wrapper.properties.insert("background", "transparent");
        wrapper.children.append(*element);
        *element = wrapper;
    }
    outputImageShadows(imageIndex, name, element);

    return true;
}

QT_END_NAMESPACE
