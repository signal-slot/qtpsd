// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef LVGLINK_H
#define LVGLINK_H

// Ink error: how far a capture is from the Photoshop composite, relative to the
// ink Photoshop drew. The RMS of (capture - composite) divided by the RMS of
// (composite - background), over every pixel and the three colour channels,
// composited over white, without any pixel tolerance. The background is the
// composite's most frequent colour, so this is for content on a flat
// background. 0 is a perfect match and a page of the background colour alone
// is 1; above 1 the capture is further off than no content at all (ink of the
// right amount that misses Photoshop's entirely gives about 1.41).
//
// The score of lvglcapture.h forgives a 1 px shift, and with it any dark pixel
// beside a white one, so it cannot tell thin text from a blank page.

#include <QtCore/QHash>
#include <QtCore/qnumeric.h>
#include <QtGui/QImage>

#include <cmath>

namespace LvglInk {

// image composited over white, as the score of lvglcapture.h does
inline QImage overWhite(const QImage &image)
{
    QImage result = image.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < result.height(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(result.scanLine(y));
        for (int x = 0; x < result.width(); ++x) {
            const int a = qAlpha(line[x]);
            const auto over = [a](int c) { return (c * a + 255 * (255 - a)) / 255; };
            line[x] = qRgb(over(qRed(line[x])), over(qGreen(line[x])), over(qBlue(line[x])));
        }
    }
    return result;
}

// The most frequent colour of image over white
inline QRgb background(const QImage &image)
{
    const QImage flat = overWhite(image);
    QHash<QRgb, qint64> counts;
    for (int y = 0; y < flat.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(flat.constScanLine(y));
        for (int x = 0; x < flat.width(); ++x)
            ++counts[line[x]];
    }
    QRgb colour = qRgb(255, 255, 255);
    qint64 most = 0;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        if (it.value() > most || (it.value() == most && it.key() > colour)) {
            colour = it.key();
            most = it.value();
        }
    }
    return colour;
}

// NaN (which passes no ceiling) when the images are null or differ in size;
// infinity when the composite has no ink and the capture differs from it
inline double inkError(const QImage &composite, const QImage &capture)
{
    if (composite.isNull() || capture.isNull() || composite.size() != capture.size())
        return qQNaN();

    const QImage truth = overWhite(composite);
    const QImage drawn = overWhite(capture);
    const QRgb back = background(composite);
    const auto squared = [](QRgb p, QRgb q) {
        const int r = qRed(p) - qRed(q);
        const int g = qGreen(p) - qGreen(q);
        const int b = qBlue(p) - qBlue(q);
        return r * r + g * g + b * b;
    };

    qint64 error = 0;
    qint64 ink = 0;
    for (int y = 0; y < truth.height(); ++y) {
        const QRgb *t = reinterpret_cast<const QRgb *>(truth.constScanLine(y));
        const QRgb *d = reinterpret_cast<const QRgb *>(drawn.constScanLine(y));
        for (int x = 0; x < truth.width(); ++x) {
            error += squared(d[x], t[x]);
            ink += squared(t[x], back);
        }
    }
    if (error == 0)
        return 0.0;
    if (ink == 0)
        return qInf();
    return std::sqrt(double(error) / double(ink));
}

} // namespace LvglInk

#endif // LVGLINK_H
