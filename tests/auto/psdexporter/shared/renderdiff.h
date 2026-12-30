// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef RENDERDIFF_H
#define RENDERDIFF_H

// Two measures that guards use next to the similarity metric (compareImages),
// which ignores small colour errors and barely sees thin text.
//
//   QVERIFY(RenderDiff::inkOverlap(truth, render) >= floor);
//   QVERIFY(RenderDiff::maxChannelDiff(truth, render, true) <= 1);
//
// Both composite the images over white first. Header-only; link Qt::Gui.

#include <QtCore/QList>
#include <QtGui/QImage>

namespace RenderDiff {

namespace Detail {

// The image composited over white, one opaque QRgb per pixel, row by row
inline QList<QRgb> overWhite(const QImage &image)
{
    const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
    QList<QRgb> pixels;
    pixels.reserve(qsizetype(argb.width()) * argb.height());
    for (int y = 0; y < argb.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x) {
            const int a = qAlpha(line[x]);
            auto blend = [a](int c) { return (c * a + 255 * (255 - a)) / 255; };
            pixels.append(qRgb(blend(qRed(line[x])), blend(qGreen(line[x])), blend(qBlue(line[x]))));
        }
    }
    return pixels;
}

inline bool comparable(const QImage &a, const QImage &b)
{
    return !a.isNull() && !b.isNull() && a.size() == b.size();
}

} // namespace Detail

// How much of the ink (255 - grey) of the two images falls on the same pixels,
// in percent: 100 * (1 - sum|truthInk - renderInk| / sum(truthInk + renderInk)).
// 100 when neither has ink; 0 for a blank or disjoint render, a size mismatch
// or a null image. Grey is qGray(), so a change of hue alone can go unseen.
inline double inkOverlap(const QImage &truth, const QImage &render)
{
    if (!Detail::comparable(truth, render))
        return 0.0;

    const QList<QRgb> t = Detail::overWhite(truth);
    const QList<QRgb> r = Detail::overWhite(render);
    qint64 difference = 0;
    qint64 total = 0;
    for (qsizetype i = 0; i < t.size(); ++i) {
        const int truthInk = 255 - qGray(t.at(i));
        const int renderInk = 255 - qGray(r.at(i));
        difference += qAbs(truthInk - renderInk);
        total += truthInk + renderInk;
    }
    if (total == 0)
        return 100.0;
    return 100.0 * (1.0 - double(difference) / double(total));
}

// The largest difference of any red, green or blue value, 0 to 255; 255 for a
// size mismatch or a null image. With ignoreEdges, pixels whose 3x3
// neighbourhood (clipped at the border) in the truth is not of one colour are
// skipped, so anti-aliasing does not count. A truth without any such flat area
// then gives 0, and so does thin text on the skipped pixels: use inkOverlap for
// that.
inline int maxChannelDiff(const QImage &truth, const QImage &render, bool ignoreEdges)
{
    if (!Detail::comparable(truth, render))
        return 255;

    const QList<QRgb> t = Detail::overWhite(truth);
    const QList<QRgb> r = Detail::overWhite(render);
    const int width = truth.width();
    const int height = truth.height();

    auto isFlat = [&](int x, int y) {
        const QRgb centre = t.at(qsizetype(y) * width + x);
        for (int ny = qMax(y - 1, 0); ny <= qMin(y + 1, height - 1); ++ny) {
            for (int nx = qMax(x - 1, 0); nx <= qMin(x + 1, width - 1); ++nx) {
                if (t.at(qsizetype(ny) * width + nx) != centre)
                    return false;
            }
        }
        return true;
    };

    int largest = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (ignoreEdges && !isFlat(x, y))
                continue;
            const QRgb a = t.at(qsizetype(y) * width + x);
            const QRgb b = r.at(qsizetype(y) * width + x);
            largest = qMax(largest, qAbs(qRed(a) - qRed(b)));
            largest = qMax(largest, qAbs(qGreen(a) - qGreen(b)));
            largest = qMax(largest, qAbs(qBlue(a) - qBlue(b)));
        }
    }
    return largest;
}

} // namespace RenderDiff

#endif // RENDERDIFF_H
