// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDSTROKERASTERIZER_P_H
#define QPSDSTROKERASTERIZER_P_H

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

#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QtMath>
#include <QtGui/QBrush>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/qpsdgradientsampler.h>
#include <QtPsdGui/qpsdguiglobal.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

QT_BEGIN_NAMESPACE

// Rasterization of Photoshop stroke effects (FrFX), shared by QPsdView and
// the exporters. Everything here works on plain images: the only outside
// input is the pattern lookup that pattern-filled strokes need.
namespace QPsdStrokeRasterizer {

// Resolves a Photoshop pattern ID (QPsdPatternFill::patternID()) to the
// pattern image, or a null image when the pattern is unknown
using PatternLookup = std::function<QImage(const QString &patternId)>;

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
// Stroke size as rendered: QPsdBorder already keeps it within Photoshop's
// range, but the buffers below are sized by it, so never trust it blindly.
inline int strokeSize(const QPsdBorder &border)
{
    return qBound(0, border.size(), QPsdBorder::MaximumSize);
}

// Photoshop allows at most this many instances of one effect
constexpr int MaximumStrokes = 10;

// Largest grown content (in pixels) strokes are rendered for. Keeps every
// w * h index and the ARGB32 buffers (4 bytes per pixel) within int.
constexpr qint64 MaximumPixels = std::numeric_limits<int>::max() / 4;

inline int margin(const QPsdBorder &border)
{
    switch (border.position()) {
    case QPsdBorder::Outer:
        return strokeSize(border) + 1;
    case QPsdBorder::Center:
        return strokeSize(border) / 2 + 1;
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
    const int size = strokeSize(border);
    float outsideWidth = 0;
    float insideWidth = 0;
    switch (border.position()) {
    case QPsdBorder::Outer:
        outsideWidth = size;
        break;
    case QPsdBorder::Inner:
        insideWidth = size;
        break;
    case QPsdBorder::Center:
        outsideWidth = insideWidth = size / 2.0f;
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

// The tiled pattern of a pattern-filled stroke over a w x h buffer whose
// top-left pixel sits at originInDocument, anchored to the document like
// Photoshop's. `patternImageFor` resolves the stroke's pattern ID to its
// image. Null when the stroke is not pattern-filled, there is no lookup or
// its pattern is unknown.
inline QImage patternBuffer(const QPsdBorder &border, const PatternLookup &patternImageFor,
                            const QPoint &originInDocument, int w, int h)
{
    if (!patternImageFor || border.fillType() != QPsdBorder::Pattern || !border.patternFill())
        return {};
    const QPsdPatternFill &fill = *border.patternFill();
    QImage patternImage = patternImageFor(fill.patternID());
    if (patternImage.isNull())
        return {};
    const qreal sc = fill.scale() / 100.0;
    if (sc != 1.0 && sc > 0) {
        patternImage = patternImage.scaled(qMax(1, qRound(patternImage.width() * sc)),
                                           qMax(1, qRound(patternImage.height() * sc)),
                                           Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    QBrush brush(patternImage);
    brush.setTransform(fill.brushTransform(-QPointF(originInDocument)));
    QImage buffer(w, h, QImage::Format_ARGB32);
    if (buffer.isNull())
        return {};
    buffer.fill(Qt::transparent);
    QPainter pp(&buffer);
    pp.fillRect(buffer.rect(), brush);
    pp.end();
    return buffer;
}

// The gradient of a gradient-filled stroke over a w x h buffer, laid out
// over `box` (the layer content bounds in buffer coordinates, grown by the
// part of the band outside the content: Photoshop's gradient box). Null
// when the stroke is not gradient-filled or its gradient has no colors.
inline QImage gradientBuffer(const QPsdBorder &border, const QRectF &box, int w, int h)
{
    if (border.fillType() != QPsdBorder::Gradient || box.isEmpty())
        return {};
    const auto spec = QtPsdGui::gradientSpecFromDescriptor(border.gradient(), border.gradientMethod(),
                                                          border.isGradientReversed());
    if (spec.colorStops.isEmpty())
        return {};
    constexpr int lutSize = 1024;
    const QList<QRgb> lut = QtPsdGui::sampleGradientLut(spec, lutSize);
    if (lut.size() != lutSize)
        return {};
    QImage buffer(w, h, QImage::Format_ARGB32);
    if (buffer.isNull())
        return {};

    const QByteArray type = border.gradientType();
    const double a = qDegreesToRadians(border.gradientAngle());
    const double ca = std::cos(a), sa = std::sin(a);
    const double scale = border.gradientScale();
    const double hw = box.width() / 2, hh = box.height() / 2;
    const QPointF c = box.center();
    // Extent of the box projected on the gradient direction
    const double lin = qMax(1e-6, (std::abs(box.width() * ca) + std::abs(box.height() * sa)) * scale);
    const double rad = qMax(1e-6, std::hypot(hw, hh) * scale);
    const double dia = qMax(1e-6, (hw + hh) * scale);

    for (int y = 0; y < h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(buffer.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const double dx = x + 0.5 - c.x();
            const double dy = -(y + 0.5 - c.y());
            const double u = dx * ca + dy * sa;   // along the gradient direction
            const double v = -dx * sa + dy * ca;  // across
            double t;
            if (type == "Rdl ")
                t = std::hypot(dx, dy) / rad;
            else if (type == "Angl")
                t = std::fmod(std::atan2(dy, dx) - a + 4 * M_PI, 2 * M_PI) / (2 * M_PI);
            else if (type == "Rflc")
                t = std::abs(u) * 2 / lin;
            else if (type == "Dmnd")
                t = (std::abs(u) + std::abs(v)) / dia;
            else
                t = 0.5 + u / lin;
            if (!(t >= 0.0))  // also catches NaN
                t = 0.0;
            t = qMin(t, 1.0);
            line[x] = lut.at(qRound(t * (lutSize - 1)));
        }
    }
    return buffer;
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
    // Gradient-filled strokes lay their gradient out over `contentRect`.
    // Pattern-filled strokes take their pattern from `patternImageFor`,
    // tiled from the document origin; `itemOriginInDocument` is where item
    // coordinate (0, 0) lies in the document.
    Strokes(const QImage &content, const QRect &contentRect,
            const QList<QPsdBorder *> &borders, qreal contentOpacity,
            const PatternLookup &patternImageFor = {},
            const QPoint &itemOriginInDocument = QPoint())
    {
        int m = 0;
        for (const QPsdBorder *border : borders) {
            if (m_borders.size() >= MaximumStrokes)
                break;
            if (border && border->isEnable() && strokeSize(*border) > 0) {
                m_borders.append(border);
                m = qMax(m, margin(*border));
            }
        }
        if (m_borders.isEmpty() || content.isNull()) {
            m_borders.clear();
            return;
        }

        // Size the grown buffers in 64 bits before allocating anything
        const qint64 grownWidth = qint64(content.width()) + 2 * qint64(m);
        const qint64 grownHeight = qint64(content.height()) + 2 * qint64(m);
        if (grownWidth * grownHeight > MaximumPixels) {
            m_borders.clear();
            return;
        }

        const QImage src = content.convertToFormat(QImage::Format_ARGB32);
        if (src.isNull()) {
            m_borders.clear();
            return;
        }
        const int w = int(grownWidth);
        const int h = int(grownHeight);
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
            QImage fill = patternBuffer(*border, patternImageFor, itemOriginInDocument + m_origin, w, h);
            const bool gradientFill = fill.isNull();
            if (gradientFill) {
                const qreal outset = border->position() == QPsdBorder::Outer ? strokeSize(*border)
                        : border->position() == QPsdBorder::Center ? strokeSize(*border) / 2.0
                                                                  : 0.0;
                const QRectF box = QRectF(QPointF(m, m), QSizeF(content.size()))
                        .adjusted(-outset, -outset, outset, outset);
                fill = gradientBuffer(*border, box, w, h);
            }
            QImage behind(w, h, QImage::Format_ARGB32);
            QImage above(w, h, QImage::Format_ARGB32);
            if (behind.isNull() || above.isNull()) {
                // out of memory: drop the strokes rather than write
                // through null scanlines
                m_borders.clear();
                m_behind.clear();
                m_above.clear();
                return;
            }
            for (int y = 0; y < h; ++y) {
                QRgb *behindLine = reinterpret_cast<QRgb *>(behind.scanLine(y));
                QRgb *aboveLine = reinterpret_cast<QRgb *>(above.scanLine(y));
                const QRgb *fillLine = fill.isNull()
                        ? nullptr : reinterpret_cast<const QRgb *>(fill.constScanLine(y));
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
                    const int red = fillLine ? qRed(fillLine[x]) : color.red();
                    const int green = fillLine ? qGreen(fillLine[x]) : color.green();
                    const int blue = fillLine ? qBlue(fillLine[x]) : color.blue();
                    // a gradient may itself be translucent
                    const float fillAlpha = fillLine && gradientFill ? qAlpha(fillLine[x]) / 255.0f : 1.0f;
                    behindLine[x] = qRgba(red, green, blue,
                                          qBound(0, qRound(outside * fillAlpha * 255.0f), 255));
                    aboveLine[x] = qRgba(red, green, blue,
                                         qBound(0, qRound(inside * fillAlpha * 255.0f), 255));
                }
            }
            m_behind.append(behind);
            m_above.append(above);
        }
    }

    bool isEmpty() const { return m_behind.isEmpty(); }

    // Number of rendered strokes, top-most first
    qsizetype count() const { return m_behind.size(); }
    const QPsdBorder *border(qsizetype i) const { return m_borders.at(i); }
    // ARGB32 (not premultiplied) images of stroke i, both placed at origin()
    // in item coordinates: the part painted before the content and the
    // part painted after it. Each is drawn with the layer opacity times
    // border(i)->opacity() in border(i)->blendMode().
    const QImage &behind(qsizetype i) const { return m_behind.at(i); }
    const QImage &above(qsizetype i) const { return m_above.at(i); }
    // Item coordinates of the top-left pixel of every stroke image
    QPoint origin() const { return m_origin; }

    // Paint before the layer content. Blend modes QPainter lacks are
    // composited per pixel when the painter paints on a QImage; on other
    // devices they fall back to the nearest QPainter composition mode.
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
        for (qsizetype i = images.size() - 1; i >= 0; --i) {
            const QPsdBorder *border = m_borders.at(i);
            const QImage &image = images.at(i);
            const qreal opacity = layerOpacity * border->opacity();
            QImage *device = dynamic_cast<QImage *>(painter->device());
            if (device && QtPsdGui::isCustomBlendMode(border->blendMode())) {
                const QRect deviceRect = painter->combinedTransform()
                        .mapRect(QRectF(m_origin, QSizeF(image.size()))).toAlignedRect();
                const QRect clipped = deviceRect.intersected(device->rect());
                if (clipped.isEmpty())
                    continue;
                QImage dest = device->copy(clipped).convertToFormat(QImage::Format_ARGB32_Premultiplied);
                const QImage source = image.copy(clipped.translated(-deviceRect.topLeft()))
                        .convertToFormat(QImage::Format_ARGB32_Premultiplied);
                QtPsdGui::customBlend(dest, source, border->blendMode(), opacity);
                painter->save();
                painter->resetTransform();
                painter->setCompositionMode(QPainter::CompositionMode_Source);
                painter->setOpacity(1.0);
                painter->drawImage(clipped.topLeft(), dest);
                painter->restore();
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

} // namespace QPsdStrokeRasterizer

QT_END_NAMESPACE

#endif // QPSDSTROKERASTERIZER_P_H
