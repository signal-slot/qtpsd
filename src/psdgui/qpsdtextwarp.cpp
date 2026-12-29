// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdtextwarp.h"

#include <QtCore/QHash>
#include <QtCore/QSharedData>

#include <QtPsdCore/QPsdEnum>
#include <QtPsdCore/QPsdUnitFloat>

#include <array>
#include <cmath>

QT_BEGIN_NAMESPACE

using namespace Qt::StringLiterals;

// The geometry of every style, measured on the Photoshop composites (Image
// Data) of psd-zoo text_warp/. W and H are the width and height of the box,
// b = bend / 100, P(i, j) is the control point of column i (left to right)
// and row j (top to bottom), at (i W / 3, j H / 3) before the warp, x to
// the right and y down from the box's top left corner.
//
// Circular styles use alpha = |b| * 90 degrees and R = (W / 2) / sin(alpha),
// the radius of the circle through two corners of the box whose arc between
// them spans 2 alpha. An arc of radius r spanning -alpha .. alpha is one
// cubic Bezier: its ends on the circle and the handles on the tangents,
// 4/3 tan(alpha / 2) r long.
//
//  Arc         b > 0: row j is the arc of radius R + H (1 - j / 3) around
//              (W / 2, H + R cos(alpha)), so the bottom edge keeps its
//              corners and the box fans out upwards. b < 0: row j is the
//              arc of radius R + H j / 3 around (W / 2, -R cos(alpha)): the
//              top edge keeps its corners and the box fans out downwards.
//  Arc Lower   the top row stays; the bottom row is the arc of radius R
//              through the bottom corners, bulging down for b > 0 and up
//              for b < 0; the rows between are interpolated linearly.
//  Arc Upper   the same mirrored: the bottom row stays and the top row
//              bulges up for b > 0.
//  Bulge       the top row of Arc Upper and the bottom row of Arc Lower,
//              the rows between interpolated linearly.
//  Shell Upper the top row and the ends of the second row of Arc with the
//              same bend; every other point stays.
//  Shell Lower the bottom row and the ends of the third row of Arc with
//              the opposite bend; every other point stays.
//  Flag        columns 1 and 2 move by -2 b H and +2 b H in y.
//  Wave        P(1,1) and P(1,2) move by +4/3 b H, P(2,1) and P(2,2) by
//              -4/3 b H in y; the top and bottom rows stay.
//  Fish        every column is scaled in y about the box's middle line,
//              by 1, 1 + 4 b, 1 - 4 b and 1.
//  Rise        columns 0 and 1 move by +2 b H in y.
//  Fisheye     the four inner points move away from the centre by
//              2/3 b W in x and 2/3 b H in y.
//  Inflate     the two inner points of every edge move outwards by a third
//              of b times the box size across the edge (b H / 3 for the
//              top and bottom edge, b W / 3 for the left and right edge);
//              the four inner points move away from the centre by b W / 9
//              and b H / 9.
//  Squeeze     as Inflate with every x move reversed: the left and right
//              edge move inwards while the top and bottom edge move
//              outwards.
//  Twist       the four inner points move around the centre: P(1,1) by
//              +b W in x, P(2,1) by +b H in y, P(2,2) by -b W in x and
//              P(1,2) by -b H in y.
//
// The horizontal distortion h = warpPerspective / 100 scales the heights
// about the box's middle line by 1 + h (2u - 1) before the patch (measured
// with Arc, bend 30, distortion 50).
//
// Not measured, so not supported: the vertical distortion (the composite of
// text_warp/vdistort.psd fits none of the models tried), a vertical warp
// axis, Arch and custom meshes (no psd-zoo file).

class QPsdTextWarpData : public QSharedData
{
public:
    QPsdTextWarp::Style style = QPsdTextWarp::Style::None;
    QByteArray styleName = "warpNone"_ba;
    qreal bend = 0;
    qreal horizontalDistortion = 0;
    qreal verticalDistortion = 0;
    Qt::Orientation orientation = Qt::Horizontal;
    QRectF box;

    bool supported = false;
    QString unsupportedReason;
    // Control points relative to the box's top left corner, in pixels
    std::array<QPointF, 16> points;

    void update();
};

namespace {

using Grid = std::array<QPointF, 16>;

qreal numberValue(const QVariant &value)
{
    if (value.metaType() == QMetaType::fromType<QPsdUnitFloat>())
        return value.value<QPsdUnitFloat>().value();
    return value.toDouble();
}

Grid identityGrid(qreal w, qreal h)
{
    Grid grid;
    for (int j = 0; j < 4; ++j) {
        for (int i = 0; i < 4; ++i)
            grid[j * 4 + i] = QPointF(i * w / 3.0, j * h / 3.0);
    }
    return grid;
}

// The cubic Bezier of the arc of radius r around center from -alpha to
// alpha. dir -1: the centre is below the arc (it bulges up); dir 1: the
// centre is above (it bulges down).
void arcRow(QPointF *row, const QPointF &center, qreal r, qreal alpha, qreal dir)
{
    const qreal k = 4.0 / 3.0 * std::tan(alpha / 2.0) * r;
    const qreal s = std::sin(alpha);
    const qreal c = std::cos(alpha);
    row[0] = QPointF(center.x() - r * s, center.y() + dir * r * c);
    row[3] = QPointF(center.x() + r * s, center.y() + dir * r * c);
    row[1] = row[0] + k * QPointF(c, dir * s);
    row[2] = row[3] - k * QPointF(c, -dir * s);
}

// Row j of Arc with bend b (alpha and R belong to |b|)
void arcStyleRow(QPointF *row, int j, qreal b, qreal w, qreal h, qreal alpha, qreal radius)
{
    if (b > 0)
        arcRow(row, QPointF(w / 2.0, h + radius * std::cos(alpha)), radius + h * (1.0 - j / 3.0), alpha, -1);
    else
        arcRow(row, QPointF(w / 2.0, -radius * std::cos(alpha)), radius + h * j / 3.0, alpha, 1);
}

void bernstein(qreal t, qreal *b)
{
    const qreal s = 1.0 - t;
    b[0] = s * s * s;
    b[1] = 3.0 * s * s * t;
    b[2] = 3.0 * s * t * t;
    b[3] = t * t * t;
}

} // namespace

void QPsdTextWarpData::update()
{
    using Style = QPsdTextWarp::Style;
    const qreal w = box.width();
    const qreal h = box.height();
    points = identityGrid(w, h);
    supported = false;
    unsupportedReason.clear();

    switch (style) {
    case Style::None:
        return;
    case Style::Arch:
    case Style::Custom:
    case Style::Unknown:
        unsupportedReason = u"text warp style %1"_s.arg(QString::fromLatin1(styleName));
        return;
    default:
        break;
    }
    if (orientation != Qt::Horizontal) {
        unsupportedReason = u"text warp vertical orientation"_s;
        return;
    }
    if (qAbs(verticalDistortion) > 0.001) {
        unsupportedReason = u"text warp vertical distortion"_s;
        return;
    }
    if (!(w > 0) || !(h > 0)) {
        unsupportedReason = u"text warp without a text box"_s;
        return;
    }
    supported = true;

    const qreal b = qBound(-1.0, bend / 100.0, 1.0);
    auto at = [this](int i, int j) -> QPointF & { return points[j * 4 + i]; };
    // Circular styles; a bend this small is a straight line within 1e-4 px
    const qreal alpha = qAbs(b) * M_PI_2;
    const bool bent = alpha > 1e-6;
    const qreal radius = bent ? w / 2.0 / std::sin(alpha) : 0;
    const qreal sign = b < 0 ? -1.0 : 1.0;
    QPointF row[4];

    switch (style) {
    case Style::Arc:
        if (!bent)
            break;
        for (int j = 0; j < 4; ++j) {
            arcStyleRow(row, j, b, w, h, alpha, radius);
            for (int i = 0; i < 4; ++i)
                at(i, j) = row[i];
        }
        break;
    case Style::ArcLower:
    case Style::ArcUpper:
    case Style::Bulge: {
        if (!bent)
            break;
        QPointF top[4];
        QPointF bottom[4];
        for (int i = 0; i < 4; ++i) {
            top[i] = at(i, 0);
            bottom[i] = at(i, 3);
        }
        if (style != Style::ArcLower)
            arcRow(top, QPointF(w / 2.0, sign * radius * std::cos(alpha)), radius, alpha, -sign);
        if (style != Style::ArcUpper)
            arcRow(bottom, QPointF(w / 2.0, h - sign * radius * std::cos(alpha)), radius, alpha, sign);
        for (int j = 0; j < 4; ++j) {
            for (int i = 0; i < 4; ++i)
                at(i, j) = top[i] + (bottom[i] - top[i]) * (j / 3.0);
        }
        break;
    }
    case Style::ShellUpper:
        if (!bent)
            break;
        arcStyleRow(row, 0, b, w, h, alpha, radius);
        for (int i = 0; i < 4; ++i)
            at(i, 0) = row[i];
        arcStyleRow(row, 1, b, w, h, alpha, radius);
        at(0, 1) = row[0];
        at(3, 1) = row[3];
        break;
    case Style::ShellLower:
        if (!bent)
            break;
        arcStyleRow(row, 3, -b, w, h, alpha, radius);
        for (int i = 0; i < 4; ++i)
            at(i, 3) = row[i];
        arcStyleRow(row, 2, -b, w, h, alpha, radius);
        at(0, 2) = row[0];
        at(3, 2) = row[3];
        break;
    case Style::Flag:
        for (int j = 0; j < 4; ++j) {
            at(1, j).ry() -= 2.0 * b * h;
            at(2, j).ry() += 2.0 * b * h;
        }
        break;
    case Style::Wave:
        for (int j = 1; j < 3; ++j) {
            at(1, j).ry() += 4.0 / 3.0 * b * h;
            at(2, j).ry() -= 4.0 / 3.0 * b * h;
        }
        break;
    case Style::Fish: {
        const qreal scale[4] = { 1.0, 1.0 + 4.0 * b, 1.0 - 4.0 * b, 1.0 };
        for (int j = 0; j < 4; ++j) {
            for (int i = 0; i < 4; ++i)
                at(i, j).setY(h / 2.0 + scale[i] * (j / 3.0 - 0.5) * h);
        }
        break;
    }
    case Style::Rise:
        for (int j = 0; j < 4; ++j) {
            at(0, j).ry() += 2.0 * b * h;
            at(1, j).ry() += 2.0 * b * h;
        }
        break;
    case Style::Fisheye:
        for (int j = 1; j < 3; ++j) {
            for (int i = 1; i < 3; ++i)
                at(i, j) += QPointF((i == 1 ? -1 : 1) * 2.0 / 3.0 * b * w, (j == 1 ? -1 : 1) * 2.0 / 3.0 * b * h);
        }
        break;
    case Style::Inflate:
    case Style::Squeeze: {
        // Squeeze reverses every x move
        const qreal sx = style == Style::Inflate ? 1.0 : -1.0;
        for (int k = 1; k < 3; ++k) {
            at(k, 0).ry() -= b * h / 3.0;
            at(k, 3).ry() += b * h / 3.0;
            at(0, k).rx() -= sx * b * w / 3.0;
            at(3, k).rx() += sx * b * w / 3.0;
        }
        for (int j = 1; j < 3; ++j) {
            for (int i = 1; i < 3; ++i)
                at(i, j) += QPointF((i == 1 ? -1 : 1) * sx * b * w / 9.0, (j == 1 ? -1 : 1) * b * h / 9.0);
        }
        break;
    }
    case Style::Twist:
        at(1, 1).rx() += b * w;
        at(2, 1).ry() += b * h;
        at(2, 2).rx() -= b * w;
        at(1, 2).ry() -= b * h;
        break;
    default:
        break;
    }
}

QPsdTextWarp::QPsdTextWarp()
    : d(new QPsdTextWarpData)
{}

QPsdTextWarp::QPsdTextWarp(const QPsdDescriptor &warp, const QRectF &box)
    : d(new QPsdTextWarpData)
{
    static const QHash<QByteArray, Style> styles = {
        { "warpNone"_ba, Style::None },
        { "warpArc"_ba, Style::Arc },
        { "warpArcLower"_ba, Style::ArcLower },
        { "warpArcUpper"_ba, Style::ArcUpper },
        { "warpArch"_ba, Style::Arch },
        { "warpBulge"_ba, Style::Bulge },
        { "warpShellLower"_ba, Style::ShellLower },
        { "warpShellUpper"_ba, Style::ShellUpper },
        { "warpFlag"_ba, Style::Flag },
        { "warpWave"_ba, Style::Wave },
        { "warpFish"_ba, Style::Fish },
        { "warpRise"_ba, Style::Rise },
        { "warpFisheye"_ba, Style::Fisheye },
        { "warpInflate"_ba, Style::Inflate },
        { "warpSqueeze"_ba, Style::Squeeze },
        { "warpTwist"_ba, Style::Twist },
        { "warpCustom"_ba, Style::Custom },
    };
    const auto data = warp.data();
    d->box = box;
    if (data.contains("warpStyle")) {
        const QByteArray name = data.value("warpStyle").value<QPsdEnum>().value();
        if (!name.isEmpty()) {
            d->styleName = name;
            d->style = styles.value(name, Style::Unknown);
        }
    }
    d->bend = numberValue(data.value("warpValue"));
    d->horizontalDistortion = numberValue(data.value("warpPerspective"));
    d->verticalDistortion = numberValue(data.value("warpPerspectiveOther"));
    if (data.value("warpRotate").value<QPsdEnum>().value() == "Vrtc")
        d->orientation = Qt::Vertical;
    d->update();
}

QPsdTextWarp::QPsdTextWarp(Style style, qreal bend, const QRectF &box,
                           qreal horizontalDistortion, qreal verticalDistortion,
                           Qt::Orientation orientation)
    : d(new QPsdTextWarpData)
{
    static const QHash<Style, QByteArray> names = {
        { Style::None, "warpNone"_ba },
        { Style::Arc, "warpArc"_ba },
        { Style::ArcLower, "warpArcLower"_ba },
        { Style::ArcUpper, "warpArcUpper"_ba },
        { Style::Arch, "warpArch"_ba },
        { Style::Bulge, "warpBulge"_ba },
        { Style::ShellLower, "warpShellLower"_ba },
        { Style::ShellUpper, "warpShellUpper"_ba },
        { Style::Flag, "warpFlag"_ba },
        { Style::Wave, "warpWave"_ba },
        { Style::Fish, "warpFish"_ba },
        { Style::Rise, "warpRise"_ba },
        { Style::Fisheye, "warpFisheye"_ba },
        { Style::Inflate, "warpInflate"_ba },
        { Style::Squeeze, "warpSqueeze"_ba },
        { Style::Twist, "warpTwist"_ba },
        { Style::Custom, "warpCustom"_ba },
    };
    d->style = style;
    d->styleName = names.value(style);
    d->bend = bend;
    d->box = box;
    d->horizontalDistortion = horizontalDistortion;
    d->verticalDistortion = verticalDistortion;
    d->orientation = orientation;
    d->update();
}

QPsdTextWarp::QPsdTextWarp(const QPsdTextWarp &other) = default;
QPsdTextWarp &QPsdTextWarp::operator=(const QPsdTextWarp &other) = default;
QPsdTextWarp::~QPsdTextWarp() = default;

QPsdTextWarp::Style QPsdTextWarp::style() const
{
    return d->style;
}

QByteArray QPsdTextWarp::styleName() const
{
    return d->styleName;
}

qreal QPsdTextWarp::bend() const
{
    return d->bend;
}

qreal QPsdTextWarp::horizontalDistortion() const
{
    return d->horizontalDistortion;
}

qreal QPsdTextWarp::verticalDistortion() const
{
    return d->verticalDistortion;
}

Qt::Orientation QPsdTextWarp::orientation() const
{
    return d->orientation;
}

QRectF QPsdTextWarp::box() const
{
    return d->box;
}

bool QPsdTextWarp::isNull() const
{
    return d->style == Style::None;
}

bool QPsdTextWarp::isSupported() const
{
    return d->supported;
}

QString QPsdTextWarp::unsupportedReason() const
{
    return d->unsupportedReason;
}

QList<QPointF> QPsdTextWarp::controlPoints() const
{
    QList<QPointF> ret;
    ret.reserve(16);
    for (const QPointF &point : d->points)
        ret.append(point + d->box.topLeft());
    return ret;
}

QPointF QPsdTextWarp::map(const QPointF &point) const
{
    if (!d->supported)
        return point;
    const qreal u = (point.x() - d->box.left()) / d->box.width();
    qreal v = (point.y() - d->box.top()) / d->box.height();
    const qreal distortion = qBound(-1.0, d->horizontalDistortion / 100.0, 1.0);
    v = 0.5 + (v - 0.5) * (1.0 + distortion * (2.0 * u - 1.0));
    qreal bu[4];
    qreal bv[4];
    bernstein(u, bu);
    bernstein(v, bv);
    QPointF ret = d->box.topLeft();
    for (int j = 0; j < 4; ++j) {
        for (int i = 0; i < 4; ++i)
            ret += bu[i] * bv[j] * d->points[j * 4 + i];
    }
    return ret;
}

QT_END_NAMESPACE
