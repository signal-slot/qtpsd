// Copyright (C) 2025 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef QPSDCUSTOMBLEND_P_H
#define QPSDCUSTOMBLEND_P_H

#include <QtCore/QVector>
#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtGui/QOpenGLContext>
#include <QtGui/QOpenGLFunctions>
#include <QtGui/QPainter>
#include <QtPsdGui/QPsdAbstractLayerItem>
#include <QtPsdCore/QPsdLayerBlendingRangesData>

QT_BEGIN_NAMESPACE

// --- Blend If (layer blending ranges) ---------------------------------------

// Visibility weight of a channel value under one Blend If slider pair:
// 0 outside blackLow..whiteHigh, 1 inside blackHigh..whiteLow, and a linear
// fade across the split halves of the sliders
inline qreal psdBlendIfWeight(int value, const QPsdLayerBlendingRangesData::Range &range)
{
    if (range.isDefault())
        return 1.0;
    if (value < range.blackLow || value > range.whiteHigh)
        return 0.0;
    if (value < range.blackHigh)
        return qreal(value - range.blackLow) / qreal(range.blackHigh - range.blackLow);
    if (value > range.whiteLow)
        return qreal(range.whiteHigh - value) / qreal(range.whiteHigh - range.whiteLow);
    return 1.0;
}

// Gray value Photoshop tests against the composite gray sliders
inline int psdBlendIfGray(int r, int g, int b)
{
    return (r * 77 + g * 151 + b * 28 + 128) >> 8;
}

// Fade `src` (premultiplied) by the layer's Blend If ranges: "This Layer"
// tests the layer's own pixel, "Underlying Layer" the backdrop pixel in
// `dest` (premultiplied) it is composited onto. Both images must have the
// same size.
inline void applyBlendIf(QImage &src, const QImage &dest,
                         const QPsdLayerBlendingRangesData &ranges)
{
    using Range = QPsdLayerBlendingRangesData::Range;
    const Range graySrc = ranges.grayBlendSourceRange();
    const Range grayDst = ranges.grayBlendDestinationRange();
    const auto channelSrc = ranges.channelSourceRanges();
    const auto channelDst = ranges.channelDestinationRanges();
    // Per-channel ranges apply to R, G and B; any further entries (alpha,
    // spot channels) have no Blend If slider
    const bool hasChannels = channelSrc.size() >= 3 && channelDst.size() >= 3;
    const Range zero{0, 0, 0, 0};
    auto usable = [&](const Range &r) { return r != zero && !r.isDefault(); };

    const int w = qMin(src.width(), dest.width());
    const int h = qMin(src.height(), dest.height());
    for (int y = 0; y < h; ++y) {
        QRgb *srcLine = reinterpret_cast<QRgb *>(src.scanLine(y));
        const QRgb *dstLine = reinterpret_cast<const QRgb *>(dest.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb sp = srcLine[x];
            if (qAlpha(sp) == 0)
                continue;
            const QRgb s = qUnpremultiply(sp);
            qreal weight = 1.0;
            if (usable(graySrc))
                weight *= psdBlendIfWeight(psdBlendIfGray(qRed(s), qGreen(s), qBlue(s)), graySrc);
            if (hasChannels) {
                const int sv[3] = { qRed(s), qGreen(s), qBlue(s) };
                for (int c = 0; c < 3; ++c) {
                    if (usable(channelSrc.at(c)))
                        weight *= psdBlendIfWeight(sv[c], channelSrc.at(c));
                }
            }
            // Over a fully transparent backdrop there is no underlying
            // pixel to test, so the "Underlying Layer" sliders do not apply
            const QRgb dp = dstLine[x];
            if (qAlpha(dp) > 0 && weight > 0.0) {
                const QRgb d = qUnpremultiply(dp);
                if (usable(grayDst))
                    weight *= psdBlendIfWeight(psdBlendIfGray(qRed(d), qGreen(d), qBlue(d)), grayDst);
                if (hasChannels) {
                    const int dv[3] = { qRed(d), qGreen(d), qBlue(d) };
                    for (int c = 0; c < 3; ++c) {
                        if (usable(channelDst.at(c)))
                            weight *= psdBlendIfWeight(dv[c], channelDst.at(c));
                    }
                }
            }
            if (weight >= 1.0)
                continue;
            // Premultiplied: scaling all four components fades the pixel
            srcLine[x] = qRgba(qRound(qRed(sp) * weight), qRound(qGreen(sp) * weight),
                               qRound(qBlue(sp) * weight), qRound(qAlpha(sp) * weight));
        }
    }
}

// `image` (premultiplied) faded by `opacity`, each component rounded to the
// nearest level, for drawing at an opacity of 1.
// QPainter applies a constant opacity with a light bias: a layer opacity of
// 128/255 (Photoshop's "50 %") draws (200,100,50) over white as
// (228,178,153) where 255 - (255 - c) * 128 / 255 rounds to (227,177,152).
// Photoshop fades a layer and its effects to the rounded value: in
// psd-zoo/effect/drop_shadow_knockout (opacity 128/255, a drop shadow) the
// Image Data has the rounded value at every pixel of the layer and of its
// shadow, the QPainter opacity is one level lighter at all the layer's
// pixels and at 3680 of the 7584 pixels of the shadow around it, and
// truncating instead of rounding leaves those 3680 pixels one level lighter.
// The same holds for layers without effects: layer/opacity_gradient
// (opacities 26, 64, 128 and 191/255), layer/opacity, layer/opacity_99,
// layer/background_locked, fill/opacity, fill/vs_opacity and
// mask/clipping_mask_chain match the Image Data at every pixel with the
// rounded fade, and at 0 to 50 % of them with QPainter's.
// Scaling the premultiplied source is the same as mixing the blended result
// with the backdrop for every separable blend mode, so the image can be drawn
// with any QPainter composition mode afterwards.
inline QImage psdFaded(const QImage &image, qreal opacity)
{
    QImage faded = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (faded.isNull() || opacity >= 1.0)
        return faded;
    const qreal o = qBound(0.0, opacity, 1.0);
    for (int y = 0; y < faded.height(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(faded.scanLine(y));
        for (int x = 0; x < faded.width(); ++x) {
            const QRgb p = line[x];
            line[x] = qRgba(qRound(qRed(p) * o), qRound(qGreen(p) * o),
                            qRound(qBlue(p) * o), qRound(qAlpha(p) * o));
        }
    }
    return faded;
}

// Draw `image` at `at` with the painter's composition mode, faded by the
// painter's opacity times `opacity` without QPainter's rounding (psdFaded())
inline void psdDrawFaded(QPainter *painter, const QPointF &at, const QImage &image, qreal opacity)
{
    const qreal o = painter->opacity() * opacity;
    if (o <= 0.0)
        return;
    painter->save();
    painter->setOpacity(1.0);
    painter->drawImage(at, o >= 1.0 ? image : psdFaded(image, o));
    painter->restore();
}

// Whether a layer must go through drawCustomBlended(): a blend mode QPainter
// lacks, or Blend If ranges that need the backdrop pixels
inline bool psdNeedsCustomBlend(QPsdBlend::Mode mode, const QPsdLayerBlendingRangesData &ranges)
{
    return QtPsdGui::isCustomBlendMode(mode) || ranges.hasBlendIf();
}

// Composite `srcRegion` onto `destRegion` (both premultiplied, same size)
// with `blendMode` and `opacity`, after fading it by the Blend If ranges
inline void psdComposeRegion(QImage &destRegion, QImage &srcRegion,
                             QPsdBlend::Mode blendMode, qreal opacity,
                             const QPsdLayerBlendingRangesData *blendIf)
{
    if (blendIf && blendIf->hasBlendIf())
        applyBlendIf(srcRegion, destRegion, *blendIf);
    if (QtPsdGui::isCustomBlendMode(blendMode)) {
        QtPsdGui::customBlend(destRegion, srcRegion, blendMode, opacity);
    } else {
        // QPainter implements the remaining modes natively
        QPainter p(&destRegion);
        p.setCompositionMode(QtPsdGui::compositionMode(blendMode));
        p.setOpacity(opacity);
        p.drawImage(0, 0, srcRegion);
    }
}

// Perform custom per-pixel blending of `src` against the current painter backbuffer.
// Works on both raster (QImage) and OpenGL paint devices. `blendIf`, when
// given, fades the source by the layer's Blend If ranges first.
inline void drawCustomBlended(QPainter *painter, const QImage &src,
                              const QRectF &srcRect,
                              QPsdBlend::Mode blendMode, qreal opacity,
                              const QPsdLayerBlendingRangesData *blendIf = nullptr)
{
    const QTransform xf = painter->combinedTransform();
    const QRect deviceRect = xf.mapRect(srcRect).toAlignedRect();

    auto sourceRegion = [&](const QRect &clipped) {
        return src.copy(
            clipped.x() - deviceRect.x(), clipped.y() - deviceRect.y(),
            clipped.width(), clipped.height()
        ).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    };
    auto drawResult = [&](const QRect &clipped, const QImage &destRegion) {
        painter->save();
        painter->resetTransform();
        painter->setCompositionMode(QPainter::CompositionMode_Source);
        painter->setOpacity(1.0);
        painter->drawImage(clipped.topLeft(), destRegion);
        painter->restore();
    };

    // Fast path: QImage paint device — direct pixel access
    QImage *backbuffer = dynamic_cast<QImage *>(painter->device());
    if (backbuffer) {
        const QRect clipped = deviceRect.intersected(backbuffer->rect());
        if (clipped.isEmpty()) return;
        QImage destRegion = backbuffer->copy(clipped)
                                .convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QImage srcRegion = sourceRegion(clipped);
        psdComposeRegion(destRegion, srcRegion, blendMode, opacity, blendIf);
        drawResult(clipped, destRegion);
        return;
    }

    // QPixmap paint device — e.g. a QGraphicsEffect source being rendered
    // inside an enclosing effect's subtree rasterization
    QPixmap *pixmapDevice = dynamic_cast<QPixmap *>(painter->device());
    if (pixmapDevice) {
        const QRect clipped = deviceRect.intersected(pixmapDevice->rect());
        if (clipped.isEmpty()) return;
        QImage destRegion = pixmapDevice->copy(clipped).toImage()
                                .convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QImage srcRegion = sourceRegion(clipped);
        psdComposeRegion(destRegion, srcRegion, blendMode, opacity, blendIf);
        drawResult(clipped, destRegion);
        return;
    }

    // OpenGL path: read back framebuffer via glReadPixels
    QOpenGLContext *ctx = QOpenGLContext::currentContext();
    if (ctx) {
        const QSize devSize(painter->device()->width(), painter->device()->height());
        const QRect clipped = deviceRect.intersected(QRect(QPoint(0, 0), devSize));
        if (clipped.isEmpty()) return;

        // Flush pending draw commands and read framebuffer
        painter->beginNativePainting();
        QOpenGLFunctions *f = ctx->functions();
        QImage readback(clipped.width(), clipped.height(), QImage::Format_RGBA8888);
        f->glReadPixels(clipped.x(),
                        devSize.height() - clipped.y() - clipped.height(),
                        clipped.width(), clipped.height(),
                        GL_RGBA, GL_UNSIGNED_BYTE, readback.bits());
        painter->endNativePainting();

        // OpenGL Y-axis is inverted
        readback = readback.mirrored(false, true);
        QImage destRegion = readback.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QImage srcRegion = sourceRegion(clipped);
        psdComposeRegion(destRegion, srcRegion, blendMode, opacity, blendIf);
        drawResult(clipped, destRegion);
        return;
    }

    // Final fallback: no backdrop access, so Blend If cannot be evaluated
    painter->setCompositionMode(QtPsdGui::isCustomBlendMode(blendMode)
                                    ? QPainter::CompositionMode_SourceOver
                                    : QtPsdGui::compositionMode(blendMode));
    painter->setOpacity(opacity);
    painter->drawImage(srcRect.toRect(), src);
}

QT_END_NAMESPACE

#endif // QPSDCUSTOMBLEND_P_H
