// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtCore/qmath.h>
#include <QtGui/QPainter>
#include <QtPsdExporter/qpsdunsupportednames.h>

QT_BEGIN_NAMESPACE

namespace SlintExport {

// A Path mask that is an axis-aligned rectangle with circular corners of
// (possibly different) radii: a rounded rectangle with per-corner radii (the
// Figma importer's rectangleCornerRadii clip), a circle (a square with radius
// half its side) or a plain rectangle. The radii are read from the end points
// of the path segments on the bounding box edges; the path is accepted only if
// it covers the same area as that rounded rectangle, sampled on a grid and
// more finely in the corners. Anything else (a triangle, a chamfer, an
// elliptical corner, a hole) is not.
static std::optional<SlintClip> slintRoundedRectFromPath(const QPainterPath &path)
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

// The Grayscale8 mask (0 and 255, soft pixels at rounded corners only) as a
// clip, in mask pixels: an opaque rectangle whose corners are square or
// circular arcs with an antialiased edge; a circle has four arcs of half its
// side. Outside the image nothing shows.
static std::optional<SlintClip> slintClipFromMask(const QImage &mask)
{
    QRect box;
    for (int y = 0; y < mask.height(); ++y) {
        const uchar *line = mask.constScanLine(y);
        int left = 0;
        int right = mask.width() - 1;
        while (left <= right && line[left] == 0)
            ++left;
        while (right >= left && line[right] == 0)
            --right;
        if (left <= right)
            box |= QRect(QPoint(left, y), QPoint(right, y));
    }
    SlintClip clip;
    if (box.isEmpty())
        return clip; // the layer is hidden: clipped to nothing
    clip.rect = box;

    // An arc of radius r leaves (1 - pi / 4) r^2 of its corner uncovered. The
    // antialiasing leaves about 0.2px of error: rounded to half pixels
    qreal uncovered[4] = { 0, 0, 0, 0 };
    for (int y = box.top(); y <= box.bottom(); ++y) {
        const uchar *line = mask.constScanLine(y);
        for (int x = box.left(); x <= box.right(); ++x) {
            if (line[x] == 255)
                continue;
            const bool right = 2 * (x - box.left()) >= box.width();
            const bool bottom = 2 * (y - box.top()) >= box.height();
            uncovered[bottom ? (right ? 2 : 3) : (right ? 1 : 0)] += 1 - line[x] / 255.0;
        }
    }
    bool square = true;
    const qreal maxRadius = qMin(box.width(), box.height()) / 2.0;
    for (int c = 0; c < 4; ++c) {
        square = square && uncovered[c] == 0;
        const qreal radius = std::sqrt(uncovered[c] / (1 - M_PI / 4));
        if (radius > maxRadius + 0.25)
            return std::nullopt; // more is missing than an arc leaves out
        clip.radii[c] = qMin(std::round(2 * radius) / 2, maxRadius);
    }
    if (square)
        return clip;

    // Accepted only when that rounded rectangle gives the mask
    const qreal *r = clip.radii;
    const qreal w = box.width(), h = box.height();
    QPainterPath path;
    const QPointF corner[4] = { { 0, 0 }, { w, 0 }, { w, h }, { 0, h } };
    for (int c = 0; c < 4; ++c) {
        const QPointF side((c == 1 || c == 2) ? 2 * r[c] : 0, c >= 2 ? 2 * r[c] : 0);
        const QRectF circle(corner[c] - side, QSizeF(2 * r[c], 2 * r[c]));
        if (c == 0)
            path.moveTo(0, r[c]);
        if (r[c] > 0)
            path.arcTo(circle, 180 - 90 * c, -90);
        else
            path.lineTo(corner[c]); // arcTo ignores an empty rect
    }
    path.closeSubpath();
    QImage expected(box.size(), QImage::Format_Grayscale8);
    expected.fill(0);
    QPainter painter(&expected);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillPath(path, Qt::white);
    painter.end();
    // Photoshop's antialiasing is softer than Qt's. In psd-zoo psb/layer_mask
    // the pixels the path covers partly differ by up to 42 levels, and the full
    // and empty ones next to them by up to 6. All others are exact: a grey or
    // soft interior and a soft straight edge are no clip. A radius off by half
    // a pixel or a blur of 1px differ by more.
    constexpr int partial = 64;
    constexpr int besideEdge = 8;
    const QRect pixels = expected.rect();
    const auto tolerance = [&](int x, int y) {
        const int want = expected.constScanLine(y)[x];
        if (want != 0 && want != 255)
            return partial;
        const QRect around = QRect(x - 1, y - 1, 3, 3) & pixels;
        for (int ny = around.top(); ny <= around.bottom(); ++ny) {
            for (int nx = around.left(); nx <= around.right(); ++nx) {
                if (expected.constScanLine(ny)[nx] != want)
                    return besideEdge;
            }
        }
        return 0;
    };
    for (int y = 0; y < box.height(); ++y) {
        const uchar *got = mask.constScanLine(y + box.top()) + box.left();
        const uchar *want = expected.constScanLine(y);
        for (int x = 0; x < box.width(); ++x) {
            if (got[x] != want[x] && qAbs(got[x] - want[x]) > tolerance(x, y))
                return std::nullopt;
        }
    }
    return clip;
}

} // namespace SlintExport

using namespace SlintExport;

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

// The part of the document the layer can show in: its artboard, or the canvas
QRect QPsdExporterSlintPlugin::maskArea(const QModelIndex &index) const
{
    for (QModelIndex parent = index.parent(); parent.isValid(); parent = parent.parent()) {
        const auto *folder = dynamic_cast<const QPsdFolderLayerItem *>(model()->layerItem(parent));
        if (folder && folder->artboardRect().isValid())
            return folder->artboardRect();
    }
    return QRect(QPoint(0, 0), model()->size());
}

// The layer mask of a shape, text or group as a clip, like slintMaskClip
// relative to the layer's rect. A mask that is soft, grey or of another shape
// has none, and neither has the mask of a layer whose effects follow the edge
// of the masked layer: a clip would cut them.
SlintLayerMask QPsdExporterSlintPlugin::layerMaskClip(const QModelIndex &index) const
{
    SlintLayerMask ret;
    const auto *item = model()->layerItem(index);
    if (item->layerMask().isNull()) {
        ret.hidesNothing = true;
        return ret;
    }
    // Where the layer is drawn. The density of a vector mask shows it all over
    // the canvas; texts and groups may reach out of their rects.
    QRect area = maskArea(index);
    if (item->type() == QPsdAbstractLayerItem::Shape && item->vectorMaskDensity() == 255
        && item->vectorMaskFeather() <= 0 && item->layerBlur() <= 0
        && SlintExport::slintLayerEffects(item).isEmpty())
        area &= blendExtents(index);
    if (area.isEmpty()) {
        ret.hidesNothing = true;
        return ret;
    }

    const int density = item->layerMaskDensity();
    const auto shown = [density](int value) { return 255 - qRound(density * (255 - value) / 255.0); };
    const QRect inside = area & item->layerMaskRect();
    const int outside = inside == area ? 0 : shown(item->layerMaskDefaultColor());
    if (outside != 0 && outside != 255)
        return ret;
    QImage mask = item->layerMask().convertToFormat(QImage::Format_Grayscale8)
                      .copy(inside.translated(-item->layerMaskRect().topLeft()));
    bool opaque = inside == area || outside == 255;
    for (int y = 0; y < mask.height(); ++y) {
        uchar *line = mask.scanLine(y);
        for (int x = 0; x < mask.width(); ++x) {
            line[x] = uchar(shown(line[x]));
            opaque = opaque && line[x] == 255;
        }
    }
    if (opaque) {
        ret.hidesNothing = true;
        return ret;
    }
    if (outside == 255)
        return ret; // a hole

    if (item->type() != QPsdAbstractLayerItem::Folder) {
        if (item->layerBlur() > 0)
            return ret;
        for (const SlintEffect effect : SlintExport::slintLayerEffects(item)) {
            if (effect != SlintEffect::ColorOverlay && effect != SlintEffect::GradientOverlay
                && effect != SlintEffect::PatternOverlay)
                return ret;
        }
    }
    ret.clip = slintClipFromMask(mask);
    if (ret.clip)
        ret.clip->rect.translate(inside.topLeft() - item->rect().topLeft());
    return ret;
}

// A clipping wrapper around the element, or parts below it, would take the
// exported properties of a layer away from its element: such a layer keeps its
// layer mask, density and feather reported
bool QPsdExporterSlintPlugin::exportsProperties(const QModelIndex &index) const
{
    const auto hint = model()->layerHint(index);
    return inlinedInstanceDepth == 0 && !hint.id.isEmpty() && !hint.properties.isEmpty();
}

// What the layers clipped to the base at baseIndex are cut to, relative to the
// base's rect. Not set when that is no (rounded) rectangle: another shape, soft
// or translucent pixels or fill, a mask. Neither when the picture of the group is
// not just the base with the clipped layers on top (effects, a stroke, a fill
// opacity, blending options), nor when the base can change at run time, which the
// clip would not follow.
std::optional<SlintClip> QPsdExporterSlintPlugin::clippingBaseClip(const QModelIndex &baseIndex) const
{
    const auto *item = model()->layerItem(baseIndex);
    const auto hint = model()->layerHint(baseIndex);
    const auto info = item->record().additionalLayerInformation();
    if (hint.type != QPsdExporterTreeItemModel::ExportHint::Embed || exportsProperties(baseIndex)
        || slintIsFigmaMask(item) || (hint.interactive && !hint.id.isEmpty()) || item->rect().isEmpty()
        || item->record().clipping() == QPsdLayerRecord::NonBase || item->fillOpacity() < 1.0
        || item->layerBlur() > 0 || !SlintExport::slintLayerEffects(item).isEmpty()
        || slintHasSpecialBlending(item) || !item->transparencyShapesLayer()
        || (info.contains("clbl") && info.value("clbl").value<quint8>() == 0) // Blend Clipped Layers as Group
        || !layerMaskClip(baseIndex).hidesNothing)
        return std::nullopt;

    switch (item->type()) {
    case QPsdAbstractLayerItem::Shape: {
        const auto *shape = static_cast<const QPsdShapeLayerItem *>(item);
        if (shape->pen().style() != Qt::NoPen || shape->vectorMaskDensity() < 255 || shape->vectorMaskFeather() > 0)
            return std::nullopt;
        if (const QGradient *gradient = effectiveGradient(shape)) {
            const auto stops = gradient->stops();
            if (!std::all_of(stops.cbegin(), stops.cend(), [](const auto &s) { return s.second.alpha() == 255; }))
                return std::nullopt;
        } else if (const auto fill = shape->fillGradient(); !fill.lut.isEmpty()) {
            if (!std::all_of(fill.lut.cbegin(), fill.lut.cend(), [](QRgb c) { return qAlpha(c) == 255; }))
                return std::nullopt;
        } else if (shape->brush().style() != Qt::SolidPattern || shape->brush().color().alpha() < 255) {
            return std::nullopt;
        }
        const auto path = shape->pathInfo();
        SlintClip clip;
        switch (path.type) {
        case QPsdAbstractLayerItem::PathInfo::None:
            clip.rect = QRectF(QPointF(0, 0), shape->rect().size());
            return clip;
        case QPsdAbstractLayerItem::PathInfo::Rectangle:
        case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
            clip.rect = path.rect;
            for (qreal &radius : clip.radii)
                radius = qMin(path.radius, qMin(path.rect.width(), path.rect.height()) / 2);
            return clip;
        case QPsdAbstractLayerItem::PathInfo::Path:
            break;
        }
        return std::nullopt; }
    case QPsdAbstractLayerItem::Image: {
        const QImage image = item->image();
        if (image.size() != item->rect().size() || item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None)
            return std::nullopt;
        if (!image.hasAlphaChannel()) {
            SlintClip clip;
            clip.rect = image.rect();
            return clip;
        }
        QImage alpha = image.convertToFormat(QImage::Format_Alpha8);
        if (!alpha.reinterpretAsFormat(QImage::Format_Grayscale8))
            return std::nullopt;
        const auto clip = slintClipFromMask(alpha);
        return clip && !clip->rect.isEmpty() ? clip : std::nullopt; }
    default:
        return std::nullopt;
    }
}

// The layer mask as traverseTree() draws it. Image layers have it in their
// pixels, and a component is written without it
std::optional<SlintClip> QPsdExporterSlintPlugin::drawnLayerClip(const QModelIndex &index) const
{
    if (model()->layerItem(index)->type() == QPsdAbstractLayerItem::Image || exportsProperties(index)
        || model()->layerHint(index).type != QPsdExporterTreeItemModel::ExportHint::Embed)
        return std::nullopt;
    return layerMaskClip(index).clip;
}

// Does the output limit the layer to where Photoshop shows it? Not when a
// clipping mask, a mask or a blending option that hides parts of the layer, or
// of a group around it, is left out; and under a blend mode the colours are
// known below the layer's own shape at most. A fill that is wider than the
// layer's shape would then cover what Photoshop leaves untouched.
bool QPsdExporterSlintPlugin::drawsAllLimits(const QModelIndex &index) const
{
    for (QModelIndex i = index; i.isValid(); i = i.parent()) {
        const auto *item = model()->layerItem(i);
        if (slintIsClipped(model(), i) || slintHasSpecialBlending(item)
            || !slintIsPlainBlend(QPsdUnsupportedNames::effectiveBlendMode(item)))
            return false;
        if (!drawnLayerClip(i) && !layerMaskClip(i).hidesNothing)
            return false;
        // The vector mask of the shape itself is its geometry
        if (i != index && item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None
            && (!slintMaskClip(item) || item->vectorMaskDensity() < 255 || item->vectorMaskFeather() > 0
                || model()->layerHint(i).type != QPsdExporterTreeItemModel::ExportHint::Embed))
            return false;
    }
    return true;
}

// The density and the feather of the vector mask of a shape with a solid fill
// and nothing else (a stroke, effects or a blend mode over what the wider fill
// covers). The fill has no edge of its own, so
//  - density d shows it at 1 - d all over the canvas: a second fill below the
//    shape, unless something that limits it is left out (drawsAllLimits);
//  - feather blurs the mask with a Gaussian of that sigma. Slint blurs box
//    shadows with a Gaussian of sigma = blur / 2, so the shadow of a (rounded)
//    rectangle is the feathered shape. The rectangle itself has a hard edge
//    and has to be opaque to cast the full shadow: it lies next to the
//    canvas, in an element that clips to the canvas.
// Both together give 1 - d + d * feathered, as Photoshop does. The FemtoVG
// and Skia renderers draw drop shadows.
void QPsdExporterSlintPlugin::outputSoftVectorMask(const QModelIndex &index, Element *element) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(index));
    const auto path = shape->pathInfo();
    const qreal density = shape->vectorMaskDensity() / 255.0;
    const qreal feather = shape->vectorMaskFeather();
    if (path.type == QPsdAbstractLayerItem::PathInfo::None
        || shape->vectorMask().type == QPsdAbstractLayerItem::PathInfo::None
        || (density >= 1 && feather <= 0))
        return;
    const QColor color = shape->brush().color();
    if (effectiveGradient(shape) || shape->brush().style() != Qt::SolidPattern || color.alpha() != 255
        || shape->pen().style() != Qt::NoPen || shape->layerBlur() > 0
        || !SlintExport::slintLayerEffects(shape).isEmpty() || !groupFolds.isEmpty()
        || !slintIsPlainBlend(QPsdUnsupportedNames::effectiveBlendMode(shape))
        || slintHasSpecialBlending(shape) || slintIsClipped(model(), index))
        return;
    const bool isRect = path.type == QPsdAbstractLayerItem::PathInfo::Rectangle
        || path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle;
    const bool drawDensity = density < 1 && drawsAllLimits(index);
    const bool drawFeather = feather > 0 && isRect;
    if (!drawDensity && !drawFeather)
        return;

    const QRect canvas = maskArea(index).translated(-shape->rect().topLeft());
    Element fill;
    fill.type = "Rectangle"_L1;
    outputRect(canvas, &fill);
    if (drawDensity) {
        QColor outside = color;
        outside.setAlphaF(1 - density);
        fill.properties.insert("background", colorToSlint(outside));
    }

    // The layer's place and opacity go to a group around both
    Element group;
    group.type = "Rectangle"_L1;
    group.id = std::exchange(element->id, QString());
    for (const auto &key : { "x"_L1, "y"_L1, "width"_L1, "height"_L1, "opacity"_L1 }) {
        if (element->properties.contains(key))
            group.properties.insert(key, element->properties.value(key));
    }
    if (drawFeather) {
        // Far enough for its hard edge to stay out of the canvas
        const qreal away = canvas.width() + path.rect.width() + qAbs(path.rect.right() - canvas.left());
        Element caster;
        caster.type = "Rectangle"_L1;
        outputRect(path.rect.translated(away - canvas.left(), -canvas.top()), &caster);
        if (path.radius > 0) {
            caster.properties.insert("border-radius", slintLength(qMin(path.radius * horizontalScale,
                qMin(path.rect.width() * horizontalScale, path.rect.height() * verticalScale) / 2.0)));
        }
        caster.properties.insert("background", colorToSlint(color));
        caster.properties.insert("drop-shadow-color", colorToSlint(color));
        caster.properties.insert("drop-shadow-offset-x", slintLength(-away * horizontalScale));
        caster.properties.insert("drop-shadow-blur", slintLength(2 * feather * unitScale));
        fill.properties.insert("clip", true);
        fill.children.append(caster);
        group.children.append(fill);
    } else {
        element->properties.remove("opacity"_L1);
        element->properties.insert("x", slintLength(0));
        element->properties.insert("y", slintLength(0));
        group.children = { fill, *element };
    }
    *element = group;
    drawn.vectorMaskDensity = drawDensity;
    drawn.vectorMaskFeather = drawFeather;
}

QT_END_NAMESPACE
