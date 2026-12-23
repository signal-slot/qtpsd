// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "figma_geometry.h"

#include <QtCore/QtMath>
#include <QtCore/QJsonValue>

#include <algorithm>
#include <cmath>

namespace FigmaGeometry {

QTransform figmaRelativeTransform(const QJsonArray &rt)
{
    if (rt.size() != 2)
        return {};
    const QJsonArray r0 = rt.at(0).toArray();
    const QJsonArray r1 = rt.at(1).toArray();
    if (r0.size() != 3 || r1.size() != 3)
        return {};
    for (const auto &row : {r0, r1})
        for (const auto &v : row)
            if (!v.isDouble())
                return {};
    return QTransform(r0.at(0).toDouble(), r1.at(0).toDouble(),
                      r0.at(1).toDouble(), r1.at(1).toDouble(),
                      r0.at(2).toDouble(), r1.at(2).toDouble());
}

bool isIdentityLinear(const QTransform &t, qreal eps)
{
    return std::abs(t.m11() - 1) < eps && std::abs(t.m22() - 1) < eps
        && std::abs(t.m12()) < eps && std::abs(t.m21()) < eps;
}

namespace {

// Appends cubic Béziers for the parametric arc t0 -> t1 of the ellipse
// (centre, rx, ry); the path must already be at the arc's start point.
void appendArc(QPainterPath &p, const QPointF &c, qreal rx, qreal ry, qreal t0, qreal t1)
{
    const qreal sweep = t1 - t0;
    const int n = std::max(1, int(std::ceil(std::abs(sweep) / (M_PI / 2) - 1e-9)));
    const qreal step = sweep / n;
    const qreal k = 4.0 / 3.0 * std::tan(step / 4);
    for (int i = 0; i < n; ++i) {
        const qreal a = t0 + i * step;
        const qreal b = a + step;
        const qreal ca = std::cos(a), sa = std::sin(a), cb = std::cos(b), sb = std::sin(b);
        p.cubicTo(c.x() + rx * (ca - k * sa), c.y() + ry * (sa + k * ca),
                  c.x() + rx * (cb + k * sb), c.y() + ry * (sb - k * cb),
                  c.x() + rx * cb, c.y() + ry * sb);
    }
}

QPointF onEllipse(const QPointF &c, qreal rx, qreal ry, qreal t)
{
    return { c.x() + rx * std::cos(t), c.y() + ry * std::sin(t) };
}

} // namespace

QPainterPath figmaArcPath(qreal w, qreal h, qreal startingAngle, qreal endingAngle, qreal innerRadius)
{
    QPainterPath p;
    p.setFillRule(Qt::OddEvenFill);
    const QPointF c(w / 2, h / 2);
    const qreal rx = w / 2, ry = h / 2;
    const qreal ir = std::clamp<qreal>(innerRadius, 0, 1);
    const qreal sweep = endingAngle - startingAngle;
    if (std::abs(sweep) < 1e-9)
        return p;

    if (std::abs(sweep) >= 2 * M_PI - 1e-9) {
        p.addEllipse(QRectF(0, 0, w, h));
        if (ir > 0)
            p.addEllipse(c, rx * ir, ry * ir);
        return p;
    }

    p.moveTo(onEllipse(c, rx, ry, startingAngle));
    appendArc(p, c, rx, ry, startingAngle, endingAngle);
    if (ir > 0) {
        p.lineTo(onEllipse(c, rx * ir, ry * ir, endingAngle));
        appendArc(p, c, rx * ir, ry * ir, endingAngle, startingAngle);
    } else {
        p.lineTo(c);
    }
    p.closeSubpath();
    return p;
}

static QPainterPath mapToOrigin(const QPainterPath &path, const QTransform &linear)
{
    // Keep only the 2x2 part; the translation is replaced by the origin shift.
    const QTransform lin(linear.m11(), linear.m12(), linear.m21(), linear.m22(), 0, 0);
    QPainterPath mapped = lin.map(path);
    const QPointF tl = mapped.boundingRect().topLeft();
    return QTransform::fromTranslate(-tl.x(), -tl.y()).map(mapped);
}

QPainterPath figmaRotatedRectPath(QSizeF size, qreal tl, qreal tr, qreal br, qreal bl, const QTransform &linear)
{
    const qreal w = size.width(), h = size.height();
    const qreal maxR = std::min(w, h) / 2;
    tl = std::clamp<qreal>(tl, 0, maxR);
    tr = std::clamp<qreal>(tr, 0, maxR);
    br = std::clamp<qreal>(br, 0, maxR);
    bl = std::clamp<qreal>(bl, 0, maxR);

    QPainterPath p;
    if (tl <= 0 && tr <= 0 && br <= 0 && bl <= 0) {
        p.addRect(0, 0, w, h);
    } else {
        // Corner arcs as quarter ellipses (y-down, clockwise from top-left).
        p.moveTo(tl, 0);
        p.lineTo(w - tr, 0);
        if (tr > 0) appendArc(p, QPointF(w - tr, tr), tr, tr, -M_PI / 2, 0);
        p.lineTo(w, h - br);
        if (br > 0) appendArc(p, QPointF(w - br, h - br), br, br, 0, M_PI / 2);
        p.lineTo(bl, h);
        if (bl > 0) appendArc(p, QPointF(bl, h - bl), bl, bl, M_PI / 2, M_PI);
        p.lineTo(0, tl);
        if (tl > 0) appendArc(p, QPointF(tl, tl), tl, tl, M_PI, 3 * M_PI / 2);
        p.closeSubpath();
    }
    return mapToOrigin(p, linear);
}

QPainterPath figmaRotatedEllipsePath(QSizeF size, const QTransform &linear)
{
    QPainterPath p;
    p.addEllipse(QRectF(0, 0, size.width(), size.height()));
    return mapToOrigin(p, linear);
}

} // namespace FigmaGeometry
