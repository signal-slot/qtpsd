// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdeffectraster_p.h"

#include <QtCore/QLatin1String>
#include <QtCore/QtMath>

#include <algorithm>

QT_BEGIN_NAMESPACE

namespace QtPsdGui {

namespace {

// The coverage as an 8-bit alpha image (Alpha8 keeps the alpha byte of
// 32-bit formats exactly)
QImage alpha8(const QImage &coverage)
{
    if (coverage.format() == QImage::Format_Alpha8)
        return coverage;
    return coverage.convertToFormat(QImage::Format_Alpha8);
}

} // namespace

QVector<float> effectDistanceFromEdge(const QImage &coverage)
{
    const QImage a = alpha8(coverage);
    const int w = a.width();
    const int h = a.height();
    const int INF = 1 << 29;
    QVector<int> dist(w * h);
    for (int y = 0; y < h; ++y) {
        const uchar *line = a.constScanLine(y);
        for (int x = 0; x < w; ++x)
            dist[y * w + x] = line[x] >= 128 ? INF : 0;
    }
    auto relax = [&](int idx, int nIdx, int cost) {
        if (dist[nIdx] + cost < dist[idx])
            dist[idx] = dist[nIdx] + cost;
    };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int i = y * w + x;
            if (x > 0) relax(i, i - 1, 3);
            if (y > 0) relax(i, i - w, 3);
            if (x > 0 && y > 0) relax(i, i - w - 1, 4);
            if (x < w - 1 && y > 0) relax(i, i - w + 1, 4);
            // Border pixels count as adjacent to outside
            if (x == 0 || y == 0) dist[i] = qMin(dist[i], 3);
        }
    }
    for (int y = h - 1; y >= 0; --y) {
        for (int x = w - 1; x >= 0; --x) {
            const int i = y * w + x;
            if (x < w - 1) relax(i, i + 1, 3);
            if (y < h - 1) relax(i, i + w, 3);
            if (x < w - 1 && y < h - 1) relax(i, i + w + 1, 4);
            if (x > 0 && y < h - 1) relax(i, i + w - 1, 4);
            if (x == w - 1 || y == h - 1) dist[i] = qMin(dist[i], 3);
        }
    }
    QVector<float> out(w * h);
    for (int i = 0; i < w * h; ++i)
        out[i] = dist[i] / 3.0f;
    return out;
}

void effectBoxBlurField(QVector<float> &field, int w, int h, int radius)
{
    if (radius < 1)
        return;
    for (int pass = 0; pass < 2; ++pass) {
        QVector<float> tmp(w * h, 0.0f);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                float sum = 0; int n = 0;
                for (int k = -radius; k <= radius; ++k) {
                    const int nx = x + k;
                    if (nx >= 0 && nx < w) { sum += field[y * w + nx]; ++n; }
                }
                tmp[y * w + x] = sum / n;
            }
        }
        for (int x = 0; x < w; ++x) {
            for (int y = 0; y < h; ++y) {
                float sum = 0; int n = 0;
                for (int k = -radius; k <= radius; ++k) {
                    const int ny = y + k;
                    if (ny >= 0 && ny < h) { sum += tmp[ny * w + x]; ++n; }
                }
                field[y * w + x] = sum / n;
            }
        }
    }
}

QVector<float> satinField(const QImage &coverage, qreal angleDegrees, qreal distance,
                          qreal size, bool invert)
{
    const QImage a = alpha8(coverage);
    const int w = a.width();
    const int h = a.height();
    const qreal angle = qDegreesToRadians(angleDegrees);
    const int dx = qRound(qCos(angle) * distance);
    const int dy = -qRound(qSin(angle) * distance);
    auto safeAlpha = [&](int x, int y) -> int {
        if (x < 0 || x >= w || y < 0 || y >= h)
            return 0;
        return a.constScanLine(y)[x];
    };
    QVector<float> field(w * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            field[y * w + x] = qAbs(safeAlpha(x + dx, y + dy) - safeAlpha(x - dx, y - dy)) / 255.0f;
    effectBoxBlurField(field, w, h, qMax(1, qRound(size / 2.0)));
    if (invert) {
        for (auto &v : field)
            v = 1.0f - v;
    }
    return field;
}

QVector<float> satinField(const QImage &coverage, const QCborMap &satin)
{
    return satinField(coverage,
                      satin.value(QLatin1String("angle")).toDouble(),
                      satin.value(QLatin1String("distance")).toDouble(),
                      satin.value(QLatin1String("size")).toDouble(),
                      satin.value(QLatin1String("invert")).toBool());
}

QVector<float> innerGlowField(const QVector<float> &distance, qreal size, bool center)
{
    QVector<float> field(distance.size());
    const qreal s = qMax(1.0, size);
    for (int i = 0; i < distance.size(); ++i) {
        const float t = float(distance[i] / s);
        field[i] = center ? t : 1.0f - t;
    }
    return field;
}

namespace {

// One axis of the triangle convolution: two running-sum box filters of
// width r, one reaching back [i - r + 1, i] and one forward [i, i + r - 1].
// Together they weigh offset k by r - |k| (|k| < r), sum r * r; samples
// beyond the line are zero. `in` is contiguous, `out` is written every
// `stride` floats, `tmp` holds n + r - 1 floats (the backward box reaches
// r - 1 samples past the end of the line).
void triangleLine(const float *in, float *out, int n, int stride, int r, float *tmp)
{
    const int m = n + r - 1;
    double sum = 0;
    for (int i = 0; i < m; ++i) {
        if (i < n)
            sum += in[i];
        if (i - r >= 0)
            sum -= in[i - r];
        tmp[i] = float(sum);
    }
    sum = 0;
    for (int i = m - 1; i >= 0; --i) {
        sum += tmp[i];
        if (i + r < m)
            sum -= tmp[i + r];
        if (i < n)
            out[i * stride] = float(sum / (double(r) * r));
    }
}

} // namespace

QVector<float> innerGlowCenterField(const QImage &coverage, qreal size)
{
    const QImage a = alpha8(coverage);
    const int w = a.width();
    const int h = a.height();
    QVector<float> field(qsizetype(w) * h);
    if (field.isEmpty())
        return field;
    for (int y = 0; y < h; ++y) {
        const uchar *line = a.constScanLine(y);
        for (int x = 0; x < w; ++x)
            field[y * w + x] = line[x] / 255.0f;
    }
    // `size` comes unchecked from the file. Photoshop's glow size is
    // 0..250 px; reject non-finite values and clamp so qRound() is defined,
    // the buffer size cannot overflow and the passes stay O(w * h).
    constexpr qreal MaxGlowSize = 250;
    const qreal safeSize = qIsFinite(size) ? qBound(qreal(1), size, MaxGlowSize) : qreal(1);
    const int r = qRound(safeSize);
    QVector<float> line(qMax(w, h));
    QVector<float> tmp(qMax(w, h) + r - 1);
    for (int y = 0; y < h; ++y) {
        float *row = field.data() + y * w;
        std::copy(row, row + w, line.begin());
        triangleLine(line.constData(), row, w, 1, r, tmp.data());
    }
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y)
            line[y] = field[y * w + x];
        triangleLine(line.constData(), field.data() + x, h, w, r, tmp.data());
    }
    return field;
}

QVector<float> innerGlowField(const QImage &coverage, const QCborMap &innerGlow)
{
    const qreal size = innerGlow.value(QLatin1String("size")).toDouble();
    if (innerGlow.value(QLatin1String("center")).toBool())
        return innerGlowCenterField(coverage, size);
    return innerGlowField(effectDistanceFromEdge(coverage), size, false);
}

QImage effectColorImage(const QImage &coverage, const QColor &color,
                        const QVector<float> &intensity, qreal opacity)
{
    const QImage a = alpha8(coverage);
    const int w = a.width();
    const int h = a.height();
    QImage fx(w, h, QImage::Format_ARGB32);
    if (intensity.size() != qsizetype(w) * h)
        return QImage();
    for (int y = 0; y < h; ++y) {
        const uchar *cov = a.constScanLine(y);
        QRgb *out = reinterpret_cast<QRgb *>(fx.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const qreal alpha = qBound<qreal>(0.0, intensity[y * w + x], 1.0)
                * opacity * (cov[x] / 255.0);
            out[x] = qRgba(color.red(), color.green(), color.blue(), qRound(alpha * 255.0));
        }
    }
    return fx;
}

QImage effectColorImage(const QImage &coverage, const QCborMap &effect,
                        const QVector<float> &intensity)
{
    return effectColorImage(coverage, QColor(effect.value(QLatin1String("color")).toString()),
                            intensity, effect.value(QLatin1String("opacity")).toDouble(1.0));
}

QImage satinImage(const QImage &coverage, const QCborMap &satin)
{
    if (satin.isEmpty() || coverage.isNull())
        return QImage();
    return effectColorImage(coverage, satin, satinField(coverage, satin));
}

QImage innerGlowImage(const QImage &coverage, const QCborMap &innerGlow)
{
    if (innerGlow.isEmpty() || coverage.isNull())
        return QImage();
    return effectColorImage(coverage, innerGlow, innerGlowField(coverage, innerGlow));
}

QPsdBlend::Mode effectBlendMode(const QCborMap &effect)
{
    return QPsdBlend::from(effect.value(QLatin1String("mode")).toString().toLatin1());
}

QImage applyInnerEffects(const QImage &layerImage, const QCborMap &satin,
                         const QCborMap &innerGlow)
{
    if ((satin.isEmpty() && innerGlow.isEmpty()) || layerImage.isNull())
        return layerImage.convertToFormat(QImage::Format_ARGB32);
    QImage work = layerImage.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    // Both effects are clipped to the layer's own coverage; the glow reads the
    // coverage after the satin was blended, as QPsdView always did
    auto blendEffect = [&](const QCborMap &params, const QImage &fx) {
        if (fx.isNull())
            return;
        customBlend(work, fx.convertToFormat(QImage::Format_ARGB32_Premultiplied),
                    effectBlendMode(params), 1.0);
    };
    if (!satin.isEmpty())
        blendEffect(satin, satinImage(work, satin));
    if (!innerGlow.isEmpty())
        blendEffect(innerGlow, innerGlowImage(work, innerGlow));
    return work.convertToFormat(QImage::Format_ARGB32);
}

} // namespace QtPsdGui

QT_END_NAMESPACE
