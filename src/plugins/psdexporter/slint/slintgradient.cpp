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

} // namespace SlintExport

QT_END_NAMESPACE
