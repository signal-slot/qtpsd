// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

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

QT_END_NAMESPACE
