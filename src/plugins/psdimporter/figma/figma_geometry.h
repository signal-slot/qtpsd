// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef FIGMA_GEOMETRY_H
#define FIGMA_GEOMETRY_H

#include <QtCore/QJsonArray>
#include <QtCore/QSizeF>
#include <QtGui/QPainterPath>
#include <QtGui/QTransform>

// Pure geometry helpers for Figma nodes. Qt types only.
namespace FigmaGeometry {

// Parses Figma's relativeTransform [[a,b,tx],[c,d,ty]]
// (x' = a*x + b*y + tx, y' = c*x + d*y + ty). Identity if malformed.
QTransform figmaRelativeTransform(const QJsonArray &rt);

// True if the 2x2 linear part is the identity (translation is ignored).
bool isIdentityLinear(const QTransform &t, qreal eps = 1e-4);

// Figma arcData: angles in radians, clockwise from +x in y-down space;
// innerRadius is a 0..1 ratio. The ellipse is inscribed in (0,0,w,h).
// Pie sector for innerRadius <= 0, annular sector otherwise; a sweep of
// >= 2*pi gives a full ellipse / ring (OddEvenFill).
QPainterPath figmaArcPath(qreal w, qreal h, qreal startingAngle, qreal endingAngle, qreal innerRadius);

// The unrotated (rounded) rectangle of the node's own size mapped by the
// linear part of `linear`, translated so its bounding rect starts at 0,0.
QPainterPath figmaRotatedRectPath(QSizeF size, qreal tl, qreal tr, qreal br, qreal bl, const QTransform &linear);
QPainterPath figmaRotatedEllipsePath(QSizeF size, const QTransform &linear);

} // namespace FigmaGeometry

using namespace FigmaGeometry;

#endif // FIGMA_GEOMETRY_H
