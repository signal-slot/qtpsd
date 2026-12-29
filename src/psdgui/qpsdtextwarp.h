// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDTEXTWARP_H
#define QPSDTEXTWARP_H

#include <QtPsdGui/qpsdguiglobal.h>

#include <QtCore/QByteArray>
#include <QtCore/QList>
#include <QtCore/QPointF>
#include <QtCore/QRectF>
#include <QtCore/QSharedDataPointer>
#include <QtCore/QString>

#include <QtPsdCore/QPsdDescriptor>

QT_BEGIN_NAMESPACE

class QPsdTextWarpData;

// Photoshop's Warp Text (the warp descriptor of a TySh block) and its
// geometry: where the warp moves a point of the unwarped text.
//
// The warp maps the box() - the 'bounds' rectangle of the TySh text
// descriptor: the advance width of the text, ascent to descent - in text
// space, the space QPsdTextLayerItem::transform() maps to the document
// (the baseline origin is 0,0). map() takes and returns points of that
// space.
//
// The mapping is a bicubic Bezier patch over the box, the same for every
// style; only its 4 x 4 control points (controlPoints()) depend on the
// style and the bend. With (u, v) the position in the box (0,0 top left,
// 1,1 bottom right) and B0..B3 the cubic Bernstein polynomials
// (1-t)^3, 3(1-t)^2 t, 3(1-t) t^2, t^3:
//
//   v' = 0.5 + (v - 0.5) * (1 + h * (2u - 1))     h = horizontal distortion / 100
//   map(u, v) = sum over i, j of Bi(u) * Bj(v') * P[j * 4 + i]
//
// In a shader this is the 16 control points as a uniform array and the two
// lines above in the vertex stage of a grid mesh.
//
// The control points were fitted to the Photoshop composites of psd-zoo
// text_warp/ (bend 50; Arc also at -50 and 30); qpsdtextwarp.cpp lists
// them for every style. Every other bend follows the same formula and is
// not measured.
// A warp whose geometry is not measured (isSupported() false) maps every
// point to itself and says why in unsupportedReason().
class Q_PSDGUI_EXPORT QPsdTextWarp
{
public:
    enum class Style {
        None,        // warpNone or no warp descriptor
        Arc,
        ArcLower,
        ArcUpper,
        Arch,
        Bulge,
        ShellLower,
        ShellUpper,
        Flag,
        Wave,
        Fish,
        Rise,
        Fisheye,
        Inflate,
        Squeeze,
        Twist,
        Custom,      // warpCustom (a stored mesh)
        Unknown      // a warpStyle not listed here; see styleName()
    };

    QPsdTextWarp();
    // warp: the warp descriptor of the TySh block (warpStyle, warpValue,
    // warpPerspective, warpPerspectiveOther, warpRotate); box: the 'bounds'
    // of its text descriptor (text space)
    QPsdTextWarp(const QPsdDescriptor &warp, const QRectF &box);
    QPsdTextWarp(Style style, qreal bend, const QRectF &box,
                 qreal horizontalDistortion = 0, qreal verticalDistortion = 0,
                 Qt::Orientation orientation = Qt::Horizontal);
    QPsdTextWarp(const QPsdTextWarp &other);
    QPsdTextWarp &operator=(const QPsdTextWarp &other);
    ~QPsdTextWarp();

    // warpStyle, as an enum and as stored ("warpArc", ...)
    Style style() const;
    QByteArray styleName() const;
    // warpValue: the Bend slider, -100 .. 100
    qreal bend() const;
    // warpPerspective: the Horizontal Distortion slider, -100 .. 100
    qreal horizontalDistortion() const;
    // warpPerspectiveOther: the Vertical Distortion slider, -100 .. 100
    qreal verticalDistortion() const;
    // warpRotate: the axis of the warp (Hrzn or Vrtc)
    Qt::Orientation orientation() const;
    // The rectangle the warp maps, in text space
    QRectF box() const;

    // True when no warp is applied (Style::None)
    bool isNull() const;
    // True when map() implements the warp. False for no warp, an unknown
    // or unmeasured style, a vertical distortion, a vertical warp axis or
    // an empty box; unsupportedReason() then names the attribute.
    bool isSupported() const;
    QString unsupportedReason() const;

    // The 16 control points of the patch, in text space, row by row from
    // the top (index j * 4 + i, i along the width). The identity grid
    // (points at thirds of the box) when the warp is not supported.
    QList<QPointF> controlPoints() const;

    // Where the warp puts a point of the unwarped text (text space)
    QPointF map(const QPointF &point) const;

private:
    QSharedDataPointer<QPsdTextWarpData> d;
};

QT_END_NAMESPACE

#endif // QPSDTEXTWARP_H
