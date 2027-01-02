// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtGui/QTransform>
#include <QtPsdCore/QPsdDescriptor>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/QPsdPatternFill>

#include <algorithm>
#include <cmath>

QT_BEGIN_NAMESPACE

using namespace SlintExport;

// ---- Patterns ---------------------------------------------------------------
// Only the tile of a pattern is an image file, in its own size and once per
// pattern id. An Image repeats it natively (horizontal-tiling, vertical-tiling)
// inside a Rectangle that clips, also to its border-radius. A pattern overlay is
// clipped to an ellipse by a circle that is scaled in one direction. No other
// outline can be clipped in Slint: the pattern of a path stays left out and
// reported.
//
// Photoshop scales the tile and turns it counterclockwise about the origin of
// the document, where a corner of a tile lies. In the Image Data of psd-zoo
// fill/pattern.psd and pattern_angle_0.psd every pixel is that of the tile;
// the turned ones follow the same geometry, with harder edges than Slint's.
//
// An overlay with "Link with Layer" (Algn) starts at the layer's reference point
// (fxrp) instead. In effect/pattern_overlay_angle.psd that is (0, 0), and the
// tiling starts there, not at the corner of the shape; Photoshop moves the point
// with the layer (layer/moved.psd has the distance). No psd-zoo file has both a
// pattern and a moved layer.

// The layer below shows through the holes of a tile
static bool slintTileIsOpaque(const QImage &tile)
{
    if (!tile.hasAlphaChannel())
        return true;
    const QImage pixels = tile.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < pixels.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(pixels.constScanLine(y));
        if (std::any_of(line, line + pixels.width(), [](QRgb c) { return qAlpha(c) != 255; }))
            return false;
    }
    return true;
}

// Repeats the tile of pattern over area (document coordinates). The Image is
// placed relative to the top-left corner of area and is larger than area
std::optional<QPsdExporterSlintPlugin::Element> QPsdExporterSlintPlugin::patternElement(const Pattern &pattern, const QRectF &area) const
{
    const QImage tile = model()->guiLayerTreeItemModel()->patternImage(pattern.id);
    if (tile.isNull() || area.isEmpty() || !(pattern.scale > 0))
        return std::nullopt;

    // The part of the endless tiling that area shows, in whole tiles. The space
    // of the tiling has its origin where Photoshop puts a corner of a tile
    QTransform toDocument;
    toDocument.translate(pattern.origin.x(), pattern.origin.y());
    toDocument.rotate(-pattern.angle);
    toDocument.translate(pattern.phase.x(), pattern.phase.y());
    toDocument.scale(pattern.scale, pattern.scale);
    const QRectF shown = toDocument.inverted().mapRect(area);
    const auto tiles = [](qreal from, qreal to, int size, qreal *start, qreal *length) {
        *start = std::floor(from / size + 1e-6) * size;
        *length = std::ceil((to - *start) / size - 1e-6) * size;
    };
    qreal x, y, width, height;
    tiles(shown.left(), shown.right(), tile.width(), &x, &width);
    tiles(shown.top(), shown.bottom(), tile.height(), &y, &height);

    imageStore = QPsdImageStore(dir, "images"_L1);
    const QString name = imageStore.save(imageFileName(u"pattern_%1"_s.arg(pattern.id), "PNG"_L1, pattern.id.toUtf8()),
                                         tile, "PNG");
    if (name.isEmpty())
        return std::nullopt;

    // The origin of the tiling, seen from the corner of area
    const QPointF origin = toDocument.map(QPointF()) - area.topLeft();
    const bool turned = std::abs(std::remainder(pattern.angle, 360.0)) > 1e-6;
    // An export that is stretched in one direction skews a turned tile: the
    // Image is turned first and stretched by an element around it
    const bool stretched = turned && !qFuzzyCompare(horizontalScale, verticalScale);
    const qreal exportX = stretched ? 1 : horizontalScale;
    const qreal exportY = stretched ? 1 : verticalScale;

    Element image;
    image.type = "Image";
    image.properties.insert("source", u"@image-url(\"images/%1\")"_s.arg(name));
    image.properties.insert("horizontal-tiling", "repeat");
    image.properties.insert("vertical-tiling", "repeat");
    image.properties.insert("horizontal-alignment", "left");
    image.properties.insert("vertical-alignment", "top");
    image.properties.insert("x", slintLength(origin.x() * exportX + x));
    image.properties.insert("y", slintLength(origin.y() * exportY + y));
    image.properties.insert("width", slintLength(width));
    image.properties.insert("height", slintLength(height));
    if (pattern.opacity < 1)
        image.properties.insert("opacity", pattern.opacity);
    const qreal scaleX = pattern.scale * exportX;
    const qreal scaleY = pattern.scale * exportY;
    const bool scaled = std::abs(scaleX - 1) > 1e-6 || std::abs(scaleY - 1) > 1e-6;
    if (turned || scaled) {
        // Relative to the Image; it may lie outside
        image.properties.insert("transform-origin", u"{ x: %1, y: %2 }"_s.arg(slintLength(-x), slintLength(-y)));
        if (turned)
            image.properties.insert("transform-rotation", u"%1deg"_s.arg(slintPathNumber(-pattern.angle)));
        if (scaled) {
            image.properties.insert("transform-scale-x", QString::number(scaleX, 'g', 10));
            image.properties.insert("transform-scale-y", QString::number(scaleY, 'g', 10));
        }
    }
    if (!stretched)
        return image;

    Element stretch;
    stretch.type = "Rectangle";
    stretch.properties.insert("x", "0px");
    stretch.properties.insert("y", "0px");
    stretch.properties.insert("width", slintLength(area.width()));
    stretch.properties.insert("height", slintLength(area.height()));
    stretch.properties.insert("transform-origin", "{ x: 0px, y: 0px }");
    stretch.properties.insert("transform-scale-x", QString::number(horizontalScale, 'g', 10));
    stretch.properties.insert("transform-scale-y", QString::number(verticalScale, 'g', 10));
    stretch.children.append(image);
    return stretch;
}

// Draws the pattern fill of a rectangle, rounded rectangle, circle or whole layer
// into element, the Rectangle of the shape
void QPsdExporterSlintPlugin::outputPatternFill(const QPsdShapeLayerItem *shape, Element *element) const
{
    if (shape->brush().style() != Qt::NoBrush || shape->vscgPatternId().isEmpty())
        return;
    Pattern pattern;
    pattern.id = shape->vscgPatternId();
    pattern.scale = shape->vscgPatternScale();
    pattern.angle = shape->vscgPatternAngle();
    const auto info = shape->record().additionalLayerInformation();
    if (!info.contains("vscg") && info.contains("PtFl"))
        pattern.phase = QPsdPatternFill(info.value("PtFl").value<QPsdDescriptor>()).phase();

    const QRectF rect = slintFilledRect(shape);
    const auto image = patternElement(pattern, rect.translated(shape->rect().topLeft()));
    if (!image)
        return;
    drawn.patternFill = true;
    outputFillContent(shape, element, [&](Element *parent) {
        parent->properties.insert("clip", true);
        parent->children.append(*image);
    });
}

// The pattern overlay of a layer, clipped to bounds (relative to the layer): a
// Rectangle as large as its parent, which has these bounds, or the ellipse in
// them, placed in a parent with the layer's rect. hides: no pixel of the fill
// shows through
std::optional<QPsdExporterSlintPlugin::Element> QPsdExporterSlintPlugin::patternOverlayElement(
    const QPsdAbstractLayerItem *item, const QRectF &bounds, bool ellipse, bool *hides) const
{
    const QPsdPatternFill *overlay = item->patternFill();
    // Without "Transparency Shapes Layer" overlays do not follow the alpha
    if (!overlay || overlay->blendMode() != QPsdBlend::Normal || !item->transparencyShapesLayer())
        return std::nullopt;
    Pattern pattern;
    pattern.id = overlay->patternID();
    pattern.scale = overlay->scale() / 100;
    pattern.angle = overlay->angle();
    pattern.phase = overlay->phase();
    pattern.opacity = qBound<qreal>(0, overlay->opacity(), 1);
    if (overlay->aligned())
        pattern.origin = item->record().additionalLayerInformation().value("fxrp").toPointF();
    const auto image = patternElement(pattern, bounds.translated(item->rect().topLeft()));
    if (!image)
        return std::nullopt;
    if (hides) {
        *hides = pattern.opacity >= 1
            && slintTileIsOpaque(model()->guiLayerTreeItemModel()->patternImage(pattern.id));
    }
    Element top;
    top.type = "Rectangle";
    top.properties.insert("clip", true);
    if (!ellipse) {
        top.properties.insert("width", u"parent.width"_s);
        top.properties.insert("height", u"parent.height"_s);
        top.children.append(*image);
        return top;
    }

    // border-radius has circular corners only: a circle that is scaled down in
    // one direction, and a Rectangle in it that takes the scale back
    const QSizeF size(bounds.width() * horizontalScale, bounds.height() * verticalScale);
    const qreal diameter = qMax(size.width(), size.height());
    const auto scale = [](Element *element, qreal x, qreal y) {
        element->properties.insert("transform-origin", "{ x: 0px, y: 0px }");
        element->properties.insert("transform-scale-x", QString::number(x, 'g', 10));
        element->properties.insert("transform-scale-y", QString::number(y, 'g', 10));
    };
    top.properties.insert("x", slintLength(bounds.x() * horizontalScale));
    top.properties.insert("y", slintLength(bounds.y() * verticalScale));
    top.properties.insert("width", slintLength(diameter));
    top.properties.insert("height", slintLength(diameter));
    top.properties.insert("border-radius", slintLength(diameter / 2));
    scale(&top, size.width() / diameter, size.height() / diameter);
    Element content;
    content.type = "Rectangle";
    content.properties.insert("x", "0px");
    content.properties.insert("y", "0px");
    content.properties.insert("width", slintLength(size.width()));
    content.properties.insert("height", slintLength(size.height()));
    scale(&content, diameter / size.width(), diameter / size.height());
    content.children.append(*image);
    top.children.append(content);
    return top;
}

QT_END_NAMESPACE
