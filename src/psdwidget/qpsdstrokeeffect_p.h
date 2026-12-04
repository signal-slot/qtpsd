// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDSTROKEEFFECT_P_H
#define QPSDSTROKEEFFECT_P_H

//
//  W A R N I N G
//  -------------
//
// This file is not part of the QtPsd API. It exists purely as an
// implementation detail. This header file may change from version to
// version without notice, or even be removed.
//
// We mean it.
//

#include "qpsdcustomblend_p.h"

#include <QtCore/QList>
#include <QtCore/QtMath>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/qpsdguiglobal.h>

#include <algorithm>
#include <cmath>
#include <limits>

QT_BEGIN_NAMESPACE

namespace QPsdStrokeEffect {

// One dimensional squared Euclidean distance transform
// (Felzenszwalb & Huttenlocher, "Distance Transforms of Sampled Functions")
inline void distanceTransform1D(const float *f, int n, float *d, int *v, float *z)
{
    constexpr float inf = std::numeric_limits<float>::infinity();
    int k = 0;
    v[0] = 0;
    z[0] = -inf;
    z[1] = inf;
    for (int q = 1; q < n; ++q) {
        if (f[q] == inf)
            continue;
        if (f[v[k]] == inf) {
            // only infinite samples so far: restart the envelope here
            v[k] = q;
            continue;
        }
        float s = ((f[q] + float(q) * q) - (f[v[k]] + float(v[k]) * v[k])) / (2.0f * q - 2.0f * v[k]);
        while (k > 0 && s <= z[k]) {
            --k;
            s = ((f[q] + float(q) * q) - (f[v[k]] + float(v[k]) * v[k])) / (2.0f * q - 2.0f * v[k]);
        }
        ++k;
        v[k] = q;
        z[k] = s;
        z[k + 1] = inf;
    }
    if (f[v[0]] == inf) {
        for (int q = 0; q < n; ++q)
            d[q] = inf;
        return;
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[k + 1] < q)
            ++k;
        const float dq = float(q - v[k]);
        d[q] = dq * dq + f[v[k]];
    }
}

// Squared distance from every pixel center to the nearest feature pixel
// center; grid holds 0 for feature pixels and infinity elsewhere
inline void distanceTransform2D(QVector<float> &grid, int w, int h)
{
    const int n = qMax(w, h);
    QVector<float> f(n), d(n), z(n + 1);
    QVector<int> v(n);
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y)
            f[y] = grid[y * w + x];
        distanceTransform1D(f.constData(), h, d.data(), v.data(), z.data());
        for (int y = 0; y < h; ++y)
            grid[y * w + x] = d[y];
    }
    for (int y = 0; y < h; ++y) {
        float *row = grid.data() + y * w;
        distanceTransform1D(row, w, d.data(), v.data(), z.data());
        std::copy(d.constBegin(), d.constBegin() + w, row);
    }
}

// Margin the stroke grows the layer content by on each side. Even an
// inside stroke needs one transparent pixel around the content: content
// that fills its whole rect would otherwise have no edge to measure from.
inline int margin(const QPsdBorder &border)
{
    switch (border.position()) {
    case QPsdBorder::Outer:
        return qMax(0, border.size()) + 1;
    case QPsdBorder::Center:
        return qMax(0, border.size()) / 2 + 1;
    case QPsdBorder::Inner:
        break;
    }
    return 1;
}

// Coverage of a stroke band of the given width at a distance (between
// pixel centers) from the nearest pixel on the other side of the edge.
// The edge lies half a pixel from that pixel's center, so a pixel right
// next to it is fully covered by a 1px band.
inline float bandCoverage(float width, float distance)
{
    return qBound(0.0f, width + 1.0f - distance, 1.0f);
}

// Coverage of one stroke over the content grown by m pixels on every side,
// split into the part outside the content and the part inside it.
//
// Photoshop measures the stroke from wherever the content has any alpha at
// all, not from its 50% contour: a soft brush stroke gets its outside
// stroke beyond the faint fringe, and the band itself stays solid. The
// outside part only covers what the content leaves transparent, the inside
// part (measured the same way from any transparency) only what the content
// covers, and a center stroke splits its size evenly between both.
struct Coverage
{
    QVector<float> outside;
    QVector<float> inside;
};

// Coverage of a band of the given width around the pixels with a nonzero
// value
inline QVector<float> band(const QVector<uchar> &values, int w, int h, float width)
{
    constexpr float inf = std::numeric_limits<float>::infinity();
    const int n = w * h;
    QVector<float> grid(n);
    for (int i = 0; i < n; ++i)
        grid[i] = values[i] > 0 ? 0.0f : inf;
    distanceTransform2D(grid, w, h);
    for (int i = 0; i < n; ++i)
        grid[i] = bandCoverage(width, std::sqrt(grid[i]));
    return grid;
}

inline Coverage strokeCoverage(const QVector<uchar> &alpha, int w, int h, const QPsdBorder &border)
{
    float outsideWidth = 0;
    float insideWidth = 0;
    switch (border.position()) {
    case QPsdBorder::Outer:
        outsideWidth = border.size();
        break;
    case QPsdBorder::Inner:
        insideWidth = border.size();
        break;
    case QPsdBorder::Center:
        outsideWidth = insideWidth = border.size() / 2.0f;
        break;
    }

    const int n = w * h;
    Coverage coverage;
    coverage.outside.fill(0.0f, n);
    coverage.inside.fill(0.0f, n);
    if (outsideWidth > 0) {
        coverage.outside = band(alpha, w, h, outsideWidth);
        for (int i = 0; i < n; ++i)
            coverage.outside[i] *= 1.0f - alpha[i] / 255.0f;
    }
    if (insideWidth > 0) {
        QVector<uchar> transparency(n);
        for (int i = 0; i < n; ++i)
            transparency[i] = 255 - alpha[i];
        coverage.inside = band(transparency, w, h, insideWidth);
        for (int i = 0; i < n; ++i)
            coverage.inside[i] *= alpha[i] / 255.0f;
    }
    return coverage;
}

// The stroke effects (FrFX) of one layer, rendered as images in item
// coordinates. The parts outside the content go behind it, the parts
// inside it on top, so that anti-aliased content edges blend into the
// stroke instead of letting the backdrop show through.
class Strokes
{
public:
    // `borders` is ordered top-most first. `contentOpacity` is the opacity
    // the content itself is painted with (layer opacity times fill opacity).
    Strokes(const QImage &content, const QRect &contentRect,
            const QList<QPsdBorder *> &borders, qreal contentOpacity)
    {
        int m = 0;
        for (const QPsdBorder *border : borders) {
            if (border && border->isEnable() && border->size() > 0) {
                m_borders.append(border);
                m = qMax(m, margin(*border));
            }
        }
        if (m_borders.isEmpty() || content.isNull())
            return;

        const QImage src = content.convertToFormat(QImage::Format_ARGB32);
        const int w = src.width() + 2 * m;
        const int h = src.height() + 2 * m;
        QVector<uchar> alpha(w * h, 0);
        for (int y = 0; y < src.height(); ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(src.constScanLine(y));
            uchar *out = alpha.data() + (y + m) * w + m;
            for (int x = 0; x < src.width(); ++x)
                out[x] = qAlpha(line[x]);
        }
        m_origin = contentRect.topLeft() - QPoint(m, m);

        // A stroke hides the strokes below it where it covers them: each
        // one blends with what lies under the layer, never with another
        // stroke. Cut every stroke by the coverage of the ones above.
        QVector<float> occupied(w * h, 0.0f);
        for (const QPsdBorder *border : std::as_const(m_borders)) {
            const Coverage coverage = strokeCoverage(alpha, w, h, *border);
            const QColor color = border->color();
            QImage behind(w, h, QImage::Format_ARGB32);
            QImage above(w, h, QImage::Format_ARGB32);
            for (int y = 0; y < h; ++y) {
                QRgb *behindLine = reinterpret_cast<QRgb *>(behind.scanLine(y));
                QRgb *aboveLine = reinterpret_cast<QRgb *>(above.scanLine(y));
                for (int x = 0; x < w; ++x) {
                    const int i = y * w + x;
                    float outside = coverage.outside[i];
                    float inside = coverage.inside[i];
                    const float total = outside + inside;
                    if (total > 0) {
                        const float visible = qMin(total, 1.0f) * (1.0f - occupied[i]);
                        occupied[i] += visible;
                        outside *= visible / total;
                        inside *= visible / total;
                    }
                    // Painted under content of alpha A, the outside part
                    // must be boosted by 1 / (1 - A) to end up with its own
                    // share of the pixel (stroke and content add up).
                    const float contentAlpha = alpha[i] / 255.0f * float(contentOpacity);
                    if (contentAlpha < 1.0f)
                        outside = qMin(1.0f, outside / (1.0f - contentAlpha));
                    behindLine[x] = qRgba(color.red(), color.green(), color.blue(),
                                          qBound(0, qRound(outside * 255.0f), 255));
                    aboveLine[x] = qRgba(color.red(), color.green(), color.blue(),
                                         qBound(0, qRound(inside * 255.0f), 255));
                }
            }
            m_behind.append(behind);
            m_above.append(above);
        }
    }

    bool isEmpty() const { return m_behind.isEmpty(); }

    // Paint before the layer content
    void paintBehind(QPainter *painter, qreal layerOpacity) const
    {
        paint(painter, m_behind, layerOpacity);
    }

    // Paint after the layer content
    void paintAbove(QPainter *painter, qreal layerOpacity) const
    {
        paint(painter, m_above, layerOpacity);
    }

private:
    void paint(QPainter *painter, const QList<QImage> &images, qreal layerOpacity) const
    {
        // bottom-most stroke first
        for (int i = images.size() - 1; i >= 0; --i) {
            const QPsdBorder *border = m_borders.at(i);
            const QImage &image = images.at(i);
            const qreal opacity = layerOpacity * border->opacity();
            if (QtPsdGui::isCustomBlendMode(border->blendMode())) {
                drawCustomBlended(painter, image, QRectF(m_origin, QSizeF(image.size())),
                                  border->blendMode(), opacity);
            } else {
                painter->save();
                painter->setCompositionMode(QtPsdGui::compositionMode(border->blendMode()));
                painter->setOpacity(opacity);
                painter->drawImage(m_origin, image);
                painter->restore();
            }
        }
    }

    QList<const QPsdBorder *> m_borders;
    QList<QImage> m_behind;
    QList<QImage> m_above;
    QPoint m_origin;
};

} // namespace QPsdStrokeEffect

QT_END_NAMESPACE

#endif // QPSDSTROKEEFFECT_P_H
