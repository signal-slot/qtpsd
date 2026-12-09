// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdpatternoverlay_p.h"
#include "qpsdpatternfill.h"

#include <QtGui/QBrush>
#include <QtGui/QPainter>

QT_BEGIN_NAMESPACE

namespace QtPsdGui {

QImage applyPatternOverlay(const QImage &layer, const QPsdPatternFill &fill,
                           const QImage &pattern, const QPoint &layerOriginInDocument)
{
    QImage image = layer.convertToFormat(QImage::Format_ARGB32);
    if (image.isNull() || pattern.isNull())
        return image;

    QImage patternImage = pattern;
    const qreal sc = fill.scale() / 100.0;
    if (sc != 1.0 && sc > 0) {
        patternImage = patternImage.scaled(qMax(1, qRound(patternImage.width() * sc)),
                                           qMax(1, qRound(patternImage.height() * sc)),
                                           Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }

    // Tile from the document origin, not from the layer's
    QBrush brush(patternImage);
    brush.setTransform(fill.brushTransform(-QPointF(layerOriginInDocument)));
    QImage tiled(image.size(), QImage::Format_ARGB32);
    if (tiled.isNull())
        return image;
    tiled.fill(Qt::transparent);
    {
        QPainter pp(&tiled);
        pp.setCompositionMode(QPainter::CompositionMode_Source);
        pp.fillRect(tiled.rect(), brush);
    }

    // Pattern colors over the layer colors, keeping the layer alpha (no
    // premultiplication, so translucent edges keep the pattern color)
    const qreal opacity = qBound(0.0, fill.opacity(), 1.0);
    for (int y = 0; y < image.height(); ++y) {
        const QRgb *patLine = reinterpret_cast<const QRgb *>(tiled.constScanLine(y));
        QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const int a = qAlpha(line[x]);
            if (a == 0)
                continue;
            const QRgb p = patLine[x];
            if (opacity >= 1.0) {
                line[x] = qRgba(qRed(p), qGreen(p), qBlue(p), a);
            } else {
                const QRgb o = line[x];
                line[x] = qRgba(qRound(qRed(p) * opacity + qRed(o) * (1.0 - opacity)),
                                qRound(qGreen(p) * opacity + qGreen(o) * (1.0 - opacity)),
                                qRound(qBlue(p) * opacity + qBlue(o) * (1.0 - opacity)),
                                a);
            }
        }
    }
    return image;
}

} // namespace QtPsdGui

QT_END_NAMESPACE
