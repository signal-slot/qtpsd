// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "slintexporter_p.h"

#include <QtCore/QtMath>
#include <QtGui/QBrush>
#include <cmath>

QT_BEGIN_NAMESPACE

namespace SlintExport {

// The Slint brush of a linear, radial or conical gradient, as written for the
// background of a Rectangle or the fill of a Path; empty for any other gradient
QString slintGradientBrush(const QGradient *gradient, SlintGradientTarget target)
{
    switch (gradient->type()) {
    case QGradient::LinearGradient: {
        const auto linear = reinterpret_cast<const QLinearGradient *>(gradient);
        const auto angle = std::atan2(linear->finalStop().x() - linear->start().x(), linear->finalStop().y() - linear->start().y());
        // A Path fill is written with a space after the angle ("deg , ")
        const auto unit = target == SlintGradientTarget::PathFill ? "deg "_L1 : "deg"_L1;
        QStringList grad = { "@linear-gradient(" + QString::number(180.0 - angle * 180.0 / M_PI, 'f', 3) + unit };
        for (const auto &stop : linear->stops()) {
            grad.append(colorToSlint(stop.second) + " " + QString::number(stop.first * 100) + "%");
        }
        return grad.join(", ") + ")"; }
    case QGradient::RadialGradient: {
        const auto radial = reinterpret_cast<const QRadialGradient *>(gradient);
        const qreal radius = radial->radius();
        const QPointF center = radial->center();
        // Slint @radial-gradient(circle) uses CSS farthest-corner sizing
        // Scale stop positions: Qt radius vs CSS farthest-corner distance
        const qreal farthestCorner = std::sqrt(center.x() * center.x() + center.y() * center.y());
        const qreal scale = (farthestCorner > 0) ? (radius / farthestCorner) : 1.0;
        QStringList grad = { "@radial-gradient(circle" };
        const auto stops = radial->stops();
        for (const auto &stop : stops) {
            grad.append(colorToSlint(stop.second) + " " + QString::number(stop.first * scale * 100) + "%");
        }
        if (!stops.isEmpty() && scale < 1.0) {
            grad.append(colorToSlint(stops.last().second) + " 100%");
        }
        return grad.join(", ") + ")"; }
    case QGradient::ConicalGradient: {
        const auto conical = reinterpret_cast<const QConicalGradient *>(gradient);
        QStringList grad = { "@conic-gradient(from " +
            QString::number(std::fmod(90.0 - conical->angle() + 360.0, 360.0), 'f', 3) + "deg" };
        const auto qtStops = conical->stops();
        for (int i = qtStops.size() - 1; i >= 0; --i) {
            grad.append(colorToSlint(qtStops.at(i).second) + " " +
                QString::number((1.0 - qtStops.at(i).first) * 360) + "deg");
        }
        return grad.join(", ") + ")"; }
    default:
        break;
    }
    return {};
}

// The colour of Qt's stops at position t, which pads outside them
static QColor slintStopColor(const QGradientStops &stops, qreal t)
{
    if (t <= stops.constFirst().first)
        return stops.constFirst().second;
    for (qsizetype i = 1; i < stops.size(); ++i) {
        const auto &[p0, a] = stops.at(i - 1);
        const auto &[p1, b] = stops.at(i);
        if (t > p1)
            continue;
        const qreal f = p1 > p0 ? (t - p0) / (p1 - p0) : 1;
        const auto mix = [f](int from, int to) { return qRound(from + (to - from) * f); };
        return QColor(mix(a.red(), b.red()), mix(a.green(), b.green()),
                      mix(a.blue(), b.blue()), mix(a.alpha(), b.alpha()));
    }
    return stops.constLast().second;
}

} // namespace SlintExport

using namespace SlintExport;

// slintGradientBrush() measures a gradient by its element alone: the centre
// there, CSS farthest-corner sizing and the CSS gradient line. This places the
// fill gradient of a shape, whose coordinates are relative to the layer's rect,
// where it is: element is its Rectangle or Path. A gradient that is where Slint
// puts it anyway keeps the short form
QString QPsdExporterSlintPlugin::shapeGradientBrush(const QPsdShapeLayerItem *shape, const QGradient *gradient,
                                                    const Element &element, SlintGradientTarget target) const
{
    const QString plain = slintGradientBrush(gradient, target);
    if (plain.isEmpty() || gradient->stops().isEmpty())
        return plain;
    // A transform of the fill brush moves or reshapes its gradient (Figma's
    // elliptical radial fill is a unit circle): the QGradient alone does not
    // say where it is
    const QBrush fill = shape->brush();
    if (!fill.transform().isIdentity() && fill.gradient() && *fill.gradient() == *gradient)
        return plain;

    // The box of the element, relative to the layer's rect
    const auto path = shape->pathInfo();
    QRectF rect(QPointF(), QSizeF(shape->rect().size()));
    if (path.type == QPsdAbstractLayerItem::PathInfo::Rectangle
        || path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle) {
        rect = path.rect;
        // outputShapeBorder() has resized it to the outline of the stroke
        if (element.properties.contains("border-width"))
            rect = adjustRectForStroke(rect, shape->strokeAlignment(),
                                       slintStrokeWidth(shape->pen(), unitScale, true));
    }
    const QSizeF size(rect.width() * horizontalScale, rect.height() * verticalScale);
    if (size.isEmpty())
        return plain;
    const auto local = [&](const QPointF &p) {
        return QPointF((p.x() - rect.x()) * horizontalScale, (p.y() - rect.y()) * verticalScale);
    };
    const auto isMiddle = [&size](const QPointF &p) {
        return qAbs(p.x() - size.width() / 2) < 0.01 && qAbs(p.y() - size.height() / 2) < 0.01;
    };
    const auto at = [](const QPointF &p) {
        return u" at "_s + slintLength(p.x()) + u" "_s + slintLength(p.y());
    };
    const auto stopList = [](const QGradientStops &stops) {
        QString ret;
        for (const auto &stop : stops)
            ret += u", "_s + colorToSlint(stop.second) + u" "_s + QString::number(stop.first * 100) + u"%"_s;
        return ret;
    };

    switch (gradient->type()) {
    case QGradient::RadialGradient: {
        const auto radial = static_cast<const QRadialGradient *>(gradient);
        const QPointF center = local(radial->center());
        const qreal radius = radial->radius() * unitScale;
        if (radius <= 0 || (isMiddle(center) && radius <= std::hypot(center.x(), center.y()) + 0.01))
            return plain;
        return u"@radial-gradient(circle "_s + slintLength(radius) + at(center) + stopList(gradient->stops()) + u")"_s; }
    case QGradient::ConicalGradient: {
        const QPointF center = local(static_cast<const QConicalGradient *>(gradient)->center());
        if (isMiddle(center))
            return plain;
        QString ret = plain;
        return ret.insert(ret.indexOf(u','), at(center)); }
    case QGradient::LinearGradient: {
        // Only a sampled fill has the line that Photoshop draws. The brush of
        // other gradients (vector strokes' content) has approximate ends, and
        // the CSS line of their angle is closer
        const auto type = shape->fillGradient().type;
        if ((type != "Lnr " && type != "Rflc") || !fill.gradient() || *fill.gradient() != *gradient)
            return plain;
        const auto linear = static_cast<const QLinearGradient *>(gradient);
        const QPointF vector = linear->finalStop() - linear->start();
        // The change of the position per pixel of the export
        const QPointF slope = QPointF(vector.x() / horizontalScale, vector.y() / verticalScale)
            / QPointF::dotProduct(vector, vector);
        const qreal steepness = std::hypot(slope.x(), slope.y());
        if (!(steepness > 0))
            return plain;
        const QPointF direction = slope / steepness;
        // Slint's line goes through the middle, as long as CSS has it
        const qreal length = qAbs(size.width() * direction.x()) + qAbs(size.height() * direction.y());
        const QPointF middle(size.width() / 2, size.height() / 2);
        const qreal center = QPointF::dotProduct(slope, middle - local(linear->start()));
        const qreal span = length * steepness;
        // Qt's positions 0 and 1 on Slint's line
        const qreal p0 = 0.5 - center / span;
        const qreal p1 = p0 + 1 / span;
        if (qAbs(p0) < 0.001 && qAbs(p1 - 1) < 0.001)
            return plain;
        // Stops beyond the ends of the line are cut off
        const auto stops = gradient->stops();
        const auto colorAt = [&](qreal p) { return slintStopColor(stops, (p - p0) / (p1 - p0)); };
        QGradientStops placed;
        if (p0 < 0)
            placed.append({ 0, colorAt(0) });
        for (const auto &stop : stops) {
            const qreal p = p0 + stop.first * (p1 - p0);
            if (p >= 0 && p <= 1)
                placed.append({ p, stop.second });
        }
        if (p1 > 1)
            placed.append({ 1, colorAt(1) });
        qreal degrees = qRadiansToDegrees(std::atan2(direction.x(), -direction.y()));
        if (degrees < 0)
            degrees += 360;
        const auto unit = target == SlintGradientTarget::PathFill ? u"deg "_s : u"deg"_s;
        return u"@linear-gradient("_s + QString::number(degrees, 'f', 3) + unit + stopList(placed) + u")"_s; }
    default:
        break;
    }
    return plain;
}

QT_END_NAMESPACE
