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

// The stroke rasterizer lives in QtPsdGui (qpsdstrokerasterizer_p.h) so the
// exporters can share it. This header keeps QPsdView's names: it binds the
// pattern lookup to a QPsdScene and paints blend modes QPainter lacks
// through drawCustomBlended(), which also handles OpenGL and pixmap devices.

#include "qpsdcustomblend_p.h"

#include <QtPsdGui/private/qpsdstrokerasterizer_p.h>
#include <QtPsdWidget/QPsdScene>

QT_BEGIN_NAMESPACE

namespace QPsdStrokeEffect {

using QPsdStrokeRasterizer::Coverage;
using QPsdStrokeRasterizer::MaximumPixels;
using QPsdStrokeRasterizer::MaximumStrokes;
using QPsdStrokeRasterizer::PatternLookup;
using QPsdStrokeRasterizer::band;
using QPsdStrokeRasterizer::bandCoverage;
using QPsdStrokeRasterizer::distanceTransform1D;
using QPsdStrokeRasterizer::distanceTransform2D;
using QPsdStrokeRasterizer::gradientBuffer;
using QPsdStrokeRasterizer::margin;
using QPsdStrokeRasterizer::strokeCoverage;
using QPsdStrokeRasterizer::strokeSize;

// The pattern images of `scene`, or no lookup at all without a scene
inline PatternLookup scenePatterns(const QPsdScene *scene)
{
    if (!scene)
        return {};
    return [scene](const QString &patternId) { return scene->patternImage(patternId); };
}

inline QImage patternBuffer(const QPsdBorder &border, const QPsdScene *scene,
                            const QPoint &originInDocument, int w, int h)
{
    return QPsdStrokeRasterizer::patternBuffer(border, scenePatterns(scene), originInDocument, w, h);
}

class Strokes : public QPsdStrokeRasterizer::Strokes
{
public:
    Strokes(const QImage &content, const QRect &contentRect,
            const QList<QPsdBorder *> &borders, qreal contentOpacity,
            const QPsdScene *scene = nullptr, const QPoint &itemOriginInDocument = QPoint())
        : QPsdStrokeRasterizer::Strokes(content, contentRect, borders, contentOpacity,
                                        scenePatterns(scene), itemOriginInDocument)
    {
    }

    // Paint before the layer content
    void paintBehind(QPainter *painter, qreal layerOpacity) const
    {
        paint(painter, false, layerOpacity);
    }

    // Paint after the layer content
    void paintAbove(QPainter *painter, qreal layerOpacity) const
    {
        paint(painter, true, layerOpacity);
    }

private:
    void paint(QPainter *painter, bool aboveContent, qreal layerOpacity) const
    {
        // bottom-most stroke first
        for (qsizetype i = count() - 1; i >= 0; --i) {
            const QPsdBorder *stroke = border(i);
            const QImage &image = aboveContent ? above(i) : behind(i);
            const qreal opacity = layerOpacity * stroke->opacity();
            if (QtPsdGui::isCustomBlendMode(stroke->blendMode())) {
                drawCustomBlended(painter, image, QRectF(origin(), QSizeF(image.size())),
                                  stroke->blendMode(), opacity);
            } else {
                painter->save();
                painter->setCompositionMode(QtPsdGui::compositionMode(stroke->blendMode()));
                painter->setOpacity(opacity);
                painter->drawImage(origin(), image);
                painter->restore();
            }
        }
    }
};

} // namespace QPsdStrokeEffect

QT_END_NAMESPACE

#endif // QPSDSTROKEEFFECT_P_H
