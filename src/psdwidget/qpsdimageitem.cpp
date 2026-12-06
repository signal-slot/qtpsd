// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include "qpsdimageitem.h"
#include "qpsdblur_p.h"
#include "qpsdcustomblend_p.h"
#include "qpsdstrokeeffect_p.h"
#include <QtCore/QBuffer>
#include <QtCore/QDebug>
#include <QtCore/QtMath>
#include <QtGui/QImageReader>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdOglwEffect>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdWidget/QPsdScene>

QPsdImageItem::QPsdImageItem(const QModelIndex &index, const QPsdImageLayerItem *psdData, const QPsdAbstractLayerItem *maskItem, const QMap<quint32, QString> group, QGraphicsItem *parent)
    : QPsdAbstractItem(index, psdData, maskItem, group, parent)
{
}

void QPsdImageItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget)
{
    Q_UNUSED(option);
    Q_UNUSED(widget);

    const auto *layer = this->layer<QPsdImageLayerItem>();
    const auto borders = layer->borders();
    int strokeMargin = 0;
    for (const auto *border : borders)
        strokeMargin = qMax(strokeMargin, QPsdStrokeEffect::margin(*border));
    const bool hasOuterEffects = hasLayerEffects() || !borders.isEmpty();
    if (layer->opacity() >= 1.0 || !hasOuterEffects) {
        paintLayer(painter, layer->opacity(), false);
        return;
    }

    // Photoshop fades the layer together with its effects: composite both
    // into a buffer at full opacity, then draw it with the layer opacity
    // and blend mode
    const QRectF bounds = boundingRect().adjusted(-layerEffectsExtent(), -layerEffectsExtent(),
                                                  layerEffectsExtent(), layerEffectsExtent())
                              .adjusted(-strokeMargin, -strokeMargin, strokeMargin, strokeMargin);
    const QRect bufferRect = bounds.toAlignedRect();
    QImage buffer(bufferRect.size(), QImage::Format_ARGB32_Premultiplied);
    if (buffer.isNull()) {
        paintLayer(painter, layer->opacity(), false);
        return;
    }
    buffer.fill(Qt::transparent);
    {
        QPainter bp(&buffer);
        bp.translate(-bufferRect.topLeft());
        paintLayer(&bp, 1.0, true);
    }

    const auto blendMode = groupCompositionMode() != QPainter::CompositionMode_SourceOver
        ? QPsdBlend::Mode::Normal
        : layer->record().blendMode();
    const auto &blendingRanges = layer->record().layerBlendingRangesData();
    if (psdNeedsCustomBlend(blendMode, blendingRanges)) {
        drawCustomBlended(painter, buffer, QRectF(bufferRect), blendMode, layer->opacity(), &blendingRanges);
    } else {
        painter->save();
        painter->setCompositionMode(groupCompositionMode() != QPainter::CompositionMode_SourceOver
                                        ? groupCompositionMode()
                                        : QtPsdGui::compositionMode(blendMode));
        painter->setOpacity(painter->opacity() * layer->opacity());
        painter->drawImage(bufferRect.topLeft(), buffer);
        painter->restore();
    }
}

void QPsdImageItem::paintLayer(QPainter *painter, qreal layerOpacity, bool isolated)
{
    setMask(painter);

    const auto *layer = this->layer<QPsdImageLayerItem>();
    QRect r = QRect{{0, 0}, layer->rect().size()};
    QImage image = layer->image();

    // Apply transparency mask for layers without built-in alpha (e.g., CMYK-converted images)
    // For RGB images with alpha, the transparency data is already incorporated via imageDataToImage()
    const QImage transMask = layer->transparencyMask();
    if (!transMask.isNull() && !image.hasAlphaChannel()) {
        image = image.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < qMin(image.height(), transMask.height()); ++y) {
            QRgb *imgLine = reinterpret_cast<QRgb *>(image.scanLine(y));
            const uchar *maskLine = transMask.constScanLine(y);
            for (int x = 0; x < qMin(image.width(), transMask.width()); ++x) {
                imgLine[x] = qRgba(qRed(imgLine[x]), qGreen(imgLine[x]), qBlue(imgLine[x]), maskLine[x]);
            }
        }
    }

    QImage linkedImage = layer->linkedImage();
    if (!linkedImage.isNull() && transMask.isNull()) {
        // Only use linked image when there's no transparency mask
        // When a transparency mask exists, the layer image already contains the
        // correctly rasterized content (e.g., warp-transformed smart objects)
        image = linkedImage.scaled(r.width(), r.height(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
        r = QRect((r.width() - image.width()) / 2, (r.height() - image.height()) / 2, image.width(), image.height());
    }

    // Apply raster layer mask if present
    const QImage layerMask = layer->layerMask();
    if (!layerMask.isNull()) {
        const QRect maskRect = layer->layerMaskRect();
        const QRect layerRect = layer->rect();
        const int defaultColor = layer->layerMaskDefaultColor();  // 0=outside transparent, 255=outside opaque
        const int density = layer->layerMaskDensity();  // 0=no mask effect, 255=full mask

        // Convert image to ARGB32 for alpha manipulation
        image = image.convertToFormat(QImage::Format_ARGB32);

        // Apply mask: multiply alpha by density-scaled mask value
        for (int y = 0; y < image.height(); ++y) {
            QRgb *scanLine = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                // Calculate the corresponding position in the mask
                // Mask rect is in document coordinates, layer content is at (0,0) relative to layer rect
                const int maskX = (layerRect.x() + x) - maskRect.x();
                const int maskY = (layerRect.y() + y) - maskRect.y();

                int maskValue = defaultColor;  // Outside mask uses defaultColor
                if (maskX >= 0 && maskX < layerMask.width() &&
                    maskY >= 0 && maskY < layerMask.height()) {
                    // Get mask value (grayscale: 0=transparent, 255=opaque)
                    maskValue = qGray(layerMask.pixel(maskX, maskY));
                }

                // Apply density: scale mask effect (255=full, 0=no masking)
                maskValue = 255 - density * (255 - maskValue) / 255;

                // Multiply existing alpha by mask value
                const int alpha = qAlpha(scanLine[x]);
                const int newAlpha = (alpha * maskValue) / 255;
                scanLine[x] = qRgba(qRed(scanLine[x]), qGreen(scanLine[x]), qBlue(scanLine[x]), newAlpha);
            }
        }
    }

    // Inner effects (satin, inner glow) blended into the layer content,
    // masked by the content's own coverage
    {
        const QCborMap satinParams = layer->satin();
        const QCborMap glowParams = layer->innerGlow();
        if ((!satinParams.isEmpty() || !glowParams.isEmpty()) && !image.isNull()) {
            QImage work = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            const int w = work.width();
            const int h = work.height();
            auto alphaAt = [&](int x, int y) -> int {
                return qAlpha(reinterpret_cast<const QRgb *>(work.constScanLine(y))[x]);
            };
            auto blendEffect = [&](const QCborMap &params, const QVector<float> &field) {
                const QImage fx = psdEffectColorImage(w, h, QColor(params.value(QLatin1String("color")).toString()),
                                                      field, params.value(QLatin1String("opacity")).toDouble(1.0), alphaAt)
                                      .convertToFormat(QImage::Format_ARGB32_Premultiplied);
                QtPsdGui::customBlend(work, fx,
                                      QPsdBlend::from(params.value(QLatin1String("mode")).toString().toLatin1()), 1.0);
            };
            if (!satinParams.isEmpty()) {
                blendEffect(satinParams,
                            psdSatinField(w, h, satinParams.value(QLatin1String("angle")).toDouble(),
                                          satinParams.value(QLatin1String("distance")).toDouble(),
                                          satinParams.value(QLatin1String("size")).toDouble(),
                                          satinParams.value(QLatin1String("invert")).toBool(), alphaAt));
            }
            if (!glowParams.isEmpty()) {
                blendEffect(glowParams,
                            psdInnerGlowField(psdDistanceFromEdge(w, h, alphaAt),
                                              glowParams.value(QLatin1String("size")).toDouble(),
                                              glowParams.value(QLatin1String("center")).toBool()));
            }
            image = work.convertToFormat(QImage::Format_ARGB32);
        }
    }

    const auto effects = layer->effects();

    // Drop shadows and outer glows go behind the layer
    paintEffectsBehind(painter, image, r.topLeft());

    // Second pass: Apply other effects to the image
    for (const auto &effect : effects) {
        if (effect.canConvert<QPsdSofiEffect>() && !effect.canConvert<QPsdOglwEffect>()) {
            const auto sofi = effect.value<QPsdSofiEffect>();
            QColor color(sofi.nativeColor());
            color.setAlphaF(sofi.opacity());
            switch (sofi.blendMode()) {
            default: {
                // Blend the overlay color onto the content, masked by its
                // coverage. Normal mode goes through the same path: the
                // opacity must mix with the underlying pixels, which a
                // SourceIn fill does not do.
                QImage work = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                QImage fx(work.size(), QImage::Format_ARGB32);
                for (int y = 0; y < work.height(); ++y) {
                    const QRgb *src = reinterpret_cast<const QRgb *>(work.constScanLine(y));
                    QRgb *out = reinterpret_cast<QRgb *>(fx.scanLine(y));
                    for (int x = 0; x < work.width(); ++x)
                        out[x] = qRgba(color.red(), color.green(), color.blue(),
                                       qAlpha(src[x]) * color.alpha() / 255);
                }
                QtPsdGui::customBlend(work, fx.convertToFormat(QImage::Format_ARGB32_Premultiplied),
                                      sofi.blendMode(), 1.0);
                image = work.convertToFormat(QImage::Format_ARGB32);
                break; }
            }
        }
    }

    // Pattern fill overlay (from lfx2 patternFill effect)
    const auto *patternFillData = layer->patternFill();
    if (patternFillData) {
        auto *psdScene = qobject_cast<QPsdScene *>(scene());
        if (psdScene) {
            QImage patternImage = psdScene->patternImage(patternFillData->patternID());
            if (!patternImage.isNull()) {
                qreal sc = patternFillData->scale() / 100.0;
                if (sc != 1.0 && sc > 0) {
                    patternImage = patternImage.scaled(
                        qRound(patternImage.width() * sc),
                        qRound(patternImage.height() * sc),
                        Qt::IgnoreAspectRatio,
                        Qt::SmoothTransformation);
                }

                // Build the tiled pattern: align to document origin
                QBrush brush(patternImage);
                // Offset so pattern tiles from document origin, not layer origin
                const QPoint layerPos = layer->rect().topLeft();
                const QTransform transform = patternFillData->brushTransform(-QPointF(layerPos));
                brush.setTransform(transform);

                // Render pattern with the original layer's alpha mask
                // Use explicit pixel manipulation to avoid premultiplication artifacts
                QImage patternSrc(image.size(), QImage::Format_ARGB32);
                patternSrc.fill(Qt::transparent);
                {
                    QPainter pp(&patternSrc);
                    pp.setCompositionMode(QPainter::CompositionMode_Source);
                    pp.fillRect(patternSrc.rect(), brush);
                    pp.end();
                }

                image = image.convertToFormat(QImage::Format_ARGB32);
                const qreal patternOpacity = patternFillData->opacity();
                for (int y = 0; y < image.height(); ++y) {
                    const QRgb *origLine = reinterpret_cast<const QRgb *>(image.constScanLine(y));
                    const QRgb *patLine = reinterpret_cast<const QRgb *>(patternSrc.constScanLine(y));
                    QRgb *resultLine = reinterpret_cast<QRgb *>(image.scanLine(y));
                    for (int x = 0; x < image.width(); ++x) {
                        const int a = qAlpha(origLine[x]);
                        if (a > 0) {
                            const int pr = qRed(patLine[x]);
                            const int pg = qGreen(patLine[x]);
                            const int pb = qBlue(patLine[x]);
                            if (patternOpacity >= 1.0) {
                                resultLine[x] = qRgba(pr, pg, pb, a);
                            } else {
                                // Blend pattern over original at given opacity
                                const int or_ = qRed(origLine[x]);
                                const int og = qGreen(origLine[x]);
                                const int ob = qBlue(origLine[x]);
                                resultLine[x] = qRgba(
                                    qRound(pr * patternOpacity + or_ * (1.0 - patternOpacity)),
                                    qRound(pg * patternOpacity + og * (1.0 - patternOpacity)),
                                    qRound(pb * patternOpacity + ob * (1.0 - patternOpacity)),
                                    a);
                            }
                        }
                    }
                }
            }
        }
    }

    // Inner shadows and bevel and emboss shade the layer content
    applyEffectsInside(image);

    // Stroke effects (FrFX): the parts outside the content go behind it
    const QPsdStrokeEffect::Strokes strokes(image, r, layer->borders(),
                                            layerOpacity * layer->fillOpacity(),
                                            qobject_cast<QPsdScene *>(scene()),
                                            layer->rect().topLeft());
    strokes.paintBehind(painter, layerOpacity);

    // Determine the effective blend mode
    // An isolated pass draws normally; the caller applies the blend mode
    const auto blendMode = isolated || groupCompositionMode() != QPainter::CompositionMode_SourceOver
        ? QPsdBlend::Mode::Normal  // group mode already handled by QPainter
        : layer->record().blendMode();

    // Blend If needs the real backdrop: an isolated pass leaves it to the caller
    const QPsdLayerBlendingRangesData noRanges;
    const auto &blendingRanges = isolated ? noRanges : layer->record().layerBlendingRangesData();
    if (psdNeedsCustomBlend(blendMode, blendingRanges)) {
        // Custom per-pixel compositing for unsupported QPainter blend modes
        // and for Blend If ranges, which need the backdrop pixels
        const qreal opacity = layerOpacity * layer->fillOpacity();
        drawCustomBlended(painter, image, QRectF(r), blendMode, opacity, &blendingRanges);
    } else {
        const auto compositionMode = isolated
            ? QPainter::CompositionMode_SourceOver
            : groupCompositionMode() != QPainter::CompositionMode_SourceOver
            ? groupCompositionMode()
            : QtPsdGui::compositionMode(layer->record().blendMode());
        painter->setCompositionMode(compositionMode);
        // Apply both opacity and fill opacity to the layer content
        // In Photoshop: opacity affects everything, fill opacity affects only layer pixels (not effects)
        // Effects (drop shadow etc.) were already drawn above with just opacity
        painter->setOpacity(layerOpacity * layer->fillOpacity());
        // Finally, draw the layer itself
        painter->drawImage(r, image);
    }

    if (layer->hasGradientOverlay() || layer->gradient()) {
        QImage gradientImage = layer->applyGradient(image);
        painter->setOpacity(layerOpacity);
        painter->drawImage(r.topLeft(), gradientImage);
    }

    // ... and the parts inside it on top of the content and other effects
    strokes.paintAbove(painter, layerOpacity);
}

QT_END_NAMESPACE
