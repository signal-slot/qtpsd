// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include "qpsdimageitem.h"
#include "qpsdblur_p.h"
#include "qpsdcustomblend_p.h"
#include <QtCore/QBuffer>
#include <QtCore/QDebug>
#include <QtCore/QtMath>
#include <QtGui/QImageReader>
#include <QtGui/QPainter>
#include <QtPsdCore/QPsdOglwEffect>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/QPsdShadowEffect>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/qpsdgradientsampler.h>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdWidget/QPsdScene>

// Dilate the alpha channel of an image using separable max filter
// Returns an image expanded by 'radius' pixels on each side
// Replaces the colour of every pixel of \a alpha by the (rotated, scaled) tiled
// pattern, keeping its alpha. \a originInDocument is the document position of
// the image's top-left pixel, so the tiling stays anchored to the document.
static void fillWithPattern(QImage &alpha, const QPsdPatternFill &fill, QImage patternImage,
                            const QPoint &originInDocument)
{
    if (patternImage.isNull())
        return;
    const qreal sc = fill.scale() / 100.0;
    if (sc != 1.0 && sc > 0) {
        patternImage = patternImage.scaled(qRound(patternImage.width() * sc),
                                           qRound(patternImage.height() * sc),
                                           Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    QBrush brush(patternImage);
    brush.setTransform(fill.brushTransform(-QPointF(originInDocument)));
    QImage patternSrc(alpha.size(), QImage::Format_ARGB32);
    patternSrc.fill(Qt::transparent);
    {
        QPainter pp(&patternSrc);
        pp.fillRect(patternSrc.rect(), brush);
    }
    for (int y = 0; y < alpha.height(); ++y) {
        QRgb *dst = reinterpret_cast<QRgb *>(alpha.scanLine(y));
        const QRgb *pat = reinterpret_cast<const QRgb *>(patternSrc.constScanLine(y));
        for (int x = 0; x < alpha.width(); ++x) {
            const int a = qAlpha(dst[x]);
            if (a > 0)
                dst[x] = qRgba(qRed(pat[x]), qGreen(pat[x]), qBlue(pat[x]), a);
        }
    }
}

// Replaces the colour of every pixel of `img` (keeping its alpha) with the
// gradient of a gradient-filled stroke. The gradient is laid out over `box`,
// the bounds of the layer in `img` coordinates (Photoshop aligns it to the
// layer bounds, not to the stroke band).
static void applyStrokeGradient(QImage &img, const QRectF &box, const QPsdBorder *border)
{
    const auto spec = QtPsdGui::gradientSpecFromDescriptor(border->gradient(), border->gradientMethod(),
                                                          border->isGradientReversed());
    if (spec.colorStops.isEmpty() || box.isEmpty())
        return;
    constexpr int lutSize = 1024;
    const QList<QRgb> lut = QtPsdGui::sampleGradientLut(spec, lutSize);
    img = img.convertToFormat(QImage::Format_ARGB32);

    const QByteArray type = border->gradientType();
    const double a = qDegreesToRadians(border->gradientAngle());
    const double ca = std::cos(a), sa = std::sin(a);
    const double scale = border->gradientScale();
    const double hw = box.width() / 2, hh = box.height() / 2;
    const QPointF c = box.center();
    // Extent of the box projected on the gradient direction
    const double lin = qMax(1e-6, (std::abs(box.width() * ca) + std::abs(box.height() * sa)) * scale);
    const double rad = qMax(1e-6, std::hypot(hw, hh) * scale);
    const double dia = qMax(1e-6, (hw + hh) * scale);

    for (int y = 0; y < img.height(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const int al = qAlpha(line[x]);
            if (al == 0)
                continue;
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
            t = qBound(0.0, t, 1.0);
            const QRgb g = lut.at(qRound(t * (lutSize - 1)));
            line[x] = qRgba(qRed(g), qGreen(g), qBlue(g), al * qAlpha(g) / 255);
        }
    }
}

static QImage dilateAlpha(const QImage &source, int radius)
{
    const QImage img = source.convertToFormat(QImage::Format_ARGB32);
    const int srcW = img.width();
    const int srcH = img.height();
    const int outW = srcW + 2 * radius;
    const int outH = srcH + 2 * radius;

    // Extract alpha channel into a padded buffer
    QVector<uchar> alpha(outW * outH, 0);
    for (int y = 0; y < srcH; ++y) {
        const QRgb *scanLine = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < srcW; ++x) {
            alpha[(y + radius) * outW + (x + radius)] = qAlpha(scanLine[x]);
        }
    }

    // Horizontal max pass
    QVector<uchar> hMax(outW * outH, 0);
    for (int y = 0; y < outH; ++y) {
        for (int x = 0; x < outW; ++x) {
            uchar maxVal = 0;
            const int x0 = qMax(0, x - radius);
            const int x1 = qMin(outW - 1, x + radius);
            for (int dx = x0; dx <= x1; ++dx) {
                maxVal = qMax(maxVal, alpha[y * outW + dx]);
            }
            hMax[y * outW + x] = maxVal;
        }
    }

    // Vertical max pass
    QVector<uchar> dilated(outW * outH, 0);
    for (int x = 0; x < outW; ++x) {
        for (int y = 0; y < outH; ++y) {
            uchar maxVal = 0;
            const int y0 = qMax(0, y - radius);
            const int y1 = qMin(outH - 1, y + radius);
            for (int dy = y0; dy <= y1; ++dy) {
                maxVal = qMax(maxVal, hMax[dy * outW + x]);
            }
            dilated[y * outW + x] = maxVal;
        }
    }

    // Create result image with dilated alpha
    QImage result(outW, outH, QImage::Format_ARGB32);
    result.fill(Qt::transparent);
    for (int y = 0; y < outH; ++y) {
        QRgb *scanLine = reinterpret_cast<QRgb *>(result.scanLine(y));
        for (int x = 0; x < outW; ++x) {
            const uchar a = dilated[y * outW + x];
            if (a > 0) {
                scanLine[x] = qRgba(255, 255, 255, a);
            }
        }
    }

    return result;
}

QPsdImageItem::QPsdImageItem(const QModelIndex &index, const QPsdImageLayerItem *psdData, const QPsdAbstractLayerItem *maskItem, const QMap<quint32, QString> group, QGraphicsItem *parent)
    : QPsdAbstractItem(index, psdData, maskItem, group, parent)
{
}

void QPsdImageItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget)
{
    Q_UNUSED(option);
    Q_UNUSED(widget);
    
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

    // First pass: Draw drop shadows (they go behind the layer)
    for (const auto &effect : effects) {
        if (effect.canConvert<QPsdShadowEffect>()) {
            const auto dropShadow = effect.value<QPsdShadowEffect>();
            
            // Get shadow parameters (values are in 16.16 fixed-point format)
            const qreal angleDeg = dropShadow.angle() / 65536.0;
            const qreal distance = dropShadow.distance() / 65536.0;
            const qreal blur = dropShadow.blur() / 65536.0;
            const auto color = QColor(dropShadow.nativeColor());
            const auto opacity = dropShadow.opacity();

            // Calculate offset from angle and distance
            // PSD angles: 0° is right, 90° is up, 180° is left, 270° is down
            const qreal angleRad = qDegreesToRadians(angleDeg);
            const QPointF offset(
                qCos(angleRad) * distance,
                -qSin(angleRad) * distance  // Negate for PSD coordinate system
            );
            
            // Create shadow from the original image
            QImage shadowImage = image.convertToFormat(QImage::Format_ARGB32);

            // Fill ALL pixels with shadow color RGB, keeping their alpha
            // This prevents black-fringe when blur spreads alpha into
            // previously-transparent (black RGB) pixels
            for (int y = 0; y < shadowImage.height(); ++y) {
                QRgb *scanLine = reinterpret_cast<QRgb *>(shadowImage.scanLine(y));
                for (int x = 0; x < shadowImage.width(); ++x) {
                    scanLine[x] = qRgba(color.red(), color.green(), color.blue(), qAlpha(scanLine[x]));
                }
            }

            // Apply blur (3-pass box blur approximates gaussian)
            const QColor transparentShadowColor(color.red(), color.green(), color.blue(), 0);
            if (blur > 0) {
                const int blurRadius = qMax(1, static_cast<int>(blur));
                // Expand the image to accommodate blur spread
                const int margin = blurRadius * 2;
                QImage expanded(shadowImage.width() + margin * 2,
                                shadowImage.height() + margin * 2,
                                QImage::Format_ARGB32);
                expanded.fill(transparentShadowColor);
                QPainter ep(&expanded);
                ep.drawImage(margin, margin, shadowImage);
                ep.end();
                // 3-pass box blur ≈ gaussian
                boxBlurAlpha(expanded, blurRadius);
                boxBlurAlpha(expanded, blurRadius);
                boxBlurAlpha(expanded, blurRadius);
                shadowImage = expanded;
                // Adjust draw position for the expanded margin
                painter->save();
                painter->setOpacity(layer->opacity() * opacity);
                painter->drawImage(r.topLeft() + offset.toPoint() - QPoint(margin, margin), shadowImage);
                painter->restore();
            } else {
                painter->save();
                painter->setOpacity(layer->opacity() * opacity);
                painter->drawImage(r.translated(offset.toPoint()), shadowImage);
                painter->restore();
            }
        }
    }
    
    // 1.5 pass: Draw outer glow behind the layer but in front of drop shadow
    for (const auto &effect : effects) {
        if (effect.canConvert<QPsdOglwEffect>() && !effect.canConvert<QPsdShadowEffect>()) {
            const auto glow = effect.value<QPsdOglwEffect>();
            const qreal glowBlur = glow.blur() / 65536.0;  // 16.16 fixed-point
            const auto glowColor = QColor(glow.nativeColor());
            const auto glowOpacity = glow.opacity();

            if (glowBlur > 0) {
                // Create glow from the original image alpha
                const int blurRadius = qMax(1, static_cast<int>(glowBlur));
                const int margin = blurRadius * 2;
                QImage glowImage(image.width() + margin * 2,
                                 image.height() + margin * 2,
                                 QImage::Format_ARGB32);
                glowImage.fill(QColor(glowColor.red(), glowColor.green(), glowColor.blue(), 0));

                // Extract alpha from original and fill with glow color
                QImage alphaSource = image.convertToFormat(QImage::Format_ARGB32);
                for (int y = 0; y < alphaSource.height(); ++y) {
                    QRgb *scanLine = reinterpret_cast<QRgb *>(alphaSource.scanLine(y));
                    for (int x = 0; x < alphaSource.width(); ++x) {
                        const int alpha = qAlpha(scanLine[x]);
                        scanLine[x] = qRgba(glowColor.red(), glowColor.green(), glowColor.blue(), alpha);
                    }
                }
                QPainter gp(&glowImage);
                gp.drawImage(margin, margin, alphaSource);
                gp.end();

                // Blur to create glow spread
                boxBlurAlpha(glowImage, blurRadius);
                boxBlurAlpha(glowImage, blurRadius);
                boxBlurAlpha(glowImage, blurRadius);

                painter->save();
                painter->setCompositionMode(QtPsdGui::compositionMode(glow.blendMode()));
                painter->setOpacity(layer->opacity() * glowOpacity);
                painter->drawImage(r.topLeft() - QPoint(margin, margin), glowImage);
                painter->restore();
            }
        }
    }

    // Border/stroke effect (FrFX)
    const auto *border = layer->border();
    if (border && border->isEnable()) {
        const int strokeSize = border->size();
        const QColor strokeColor = border->color();
        const qreal strokeOpacity = border->opacity();
        const auto position = border->position();

        if (position == QPsdBorder::Outer || position == QPsdBorder::Center) {
            const int effectiveSize = (position == QPsdBorder::Center) ? (strokeSize + 1) / 2 : strokeSize;
            QImage dilated = dilateAlpha(image, effectiveSize);

            // Fill dilated alpha with stroke color
            for (int y = 0; y < dilated.height(); ++y) {
                QRgb *scanLine = reinterpret_cast<QRgb *>(dilated.scanLine(y));
                for (int x = 0; x < dilated.width(); ++x) {
                    const int a = qAlpha(scanLine[x]);
                    if (a > 0) {
                        scanLine[x] = qRgba(strokeColor.red(), strokeColor.green(), strokeColor.blue(), a);
                    }
                }
            }

            if (border->fillType() == QPsdBorder::Pattern && border->patternFill()) {
                if (auto *psdScene = qobject_cast<QPsdScene *>(scene()))
                    fillWithPattern(dilated, *border->patternFill(),
                                    psdScene->patternImage(border->patternFill()->patternID()),
                                    layer->rect().topLeft() - QPoint(effectiveSize, effectiveSize));
            }
            if (border->fillType() == QPsdBorder::Gradient)
                applyStrokeGradient(dilated, QRectF(QPointF(effectiveSize, effectiveSize), QSizeF(image.size())), border);

            // Draw dilated shape behind the layer image
            // The original image drawn on top will naturally cover the interior,
            // leaving only the outer stroke band visible
            painter->save();
            painter->setOpacity(layer->opacity() * strokeOpacity);
            painter->drawImage(r.topLeft() - QPoint(effectiveSize, effectiveSize), dilated);
            painter->restore();
        }
    }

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

    // Determine the effective blend mode
    const auto blendMode = groupCompositionMode() != QPainter::CompositionMode_SourceOver
        ? QPsdBlend::Mode::Normal  // group mode already handled by QPainter
        : layer->record().blendMode();

    const auto &blendingRanges = layer->record().layerBlendingRangesData();
    if (psdNeedsCustomBlend(blendMode, blendingRanges)) {
        // Custom per-pixel compositing for unsupported QPainter blend modes
        // and for Blend If ranges, which need the backdrop pixels
        const qreal opacity = layer->opacity() * layer->fillOpacity();
        drawCustomBlended(painter, image, QRectF(r), blendMode, opacity, &blendingRanges);
    } else {
        const auto compositionMode = groupCompositionMode() != QPainter::CompositionMode_SourceOver
            ? groupCompositionMode()
            : QtPsdGui::compositionMode(layer->record().blendMode());
        painter->setCompositionMode(compositionMode);
        // Apply both opacity and fill opacity to the layer content
        // In Photoshop: opacity affects everything, fill opacity affects only layer pixels (not effects)
        // Effects (drop shadow etc.) were already drawn above with just opacity
        painter->setOpacity(layer->opacity() * layer->fillOpacity());
        // Finally, draw the layer itself
        painter->drawImage(r, image);
    }

    // Border/stroke effect (FrFX) - inner strokes go on top of the layer
    if (border && border->isEnable() && border->position() == QPsdBorder::Inner) {
        const int strokeSize = border->size();
        const QColor strokeColor = border->color();
        const qreal strokeOpacity = border->opacity();

        // Dilate the image, then subtract the dilated version from the original
        // to find boundary pixels, then restrict to original alpha
        QImage dilated = dilateAlpha(image, strokeSize);

        // Fill dilated with stroke color
        for (int y = 0; y < dilated.height(); ++y) {
            QRgb *scanLine = reinterpret_cast<QRgb *>(dilated.scanLine(y));
            for (int x = 0; x < dilated.width(); ++x) {
                const int a = qAlpha(scanLine[x]);
                if (a > 0) {
                    scanLine[x] = qRgba(strokeColor.red(), strokeColor.green(), strokeColor.blue(), a);
                }
            }
        }

        // Create stroke mask: original alpha minus eroded alpha
        // Eroding = inverting alpha, dilating, inverting back
        // Simpler: create a stroke image by XOR-ing dilated with original
        QImage strokeImage(image.size(), QImage::Format_ARGB32);
        strokeImage.fill(Qt::transparent);
        {
            QPainter sp(&strokeImage);
            // Fill with stroke color using original alpha
            sp.drawImage(0, 0, image);
            sp.setCompositionMode(QPainter::CompositionMode_SourceIn);
            sp.fillRect(strokeImage.rect(), strokeColor);
            sp.end();
        }

        // Erase the interior (pixels that are far from the boundary)
        // We need to erode the alpha mask by strokeSize pixels
        // Erosion = complement of dilation of complement
        QImage eroded(image.size(), QImage::Format_ARGB32);
        eroded.fill(Qt::transparent);
        {
            // Create inverted alpha
            QImage invAlpha(image.size(), QImage::Format_ARGB32);
            invAlpha.fill(Qt::transparent);
            QImage srcImg = image.convertToFormat(QImage::Format_ARGB32);
            for (int y = 0; y < srcImg.height(); ++y) {
                const QRgb *srcLine = reinterpret_cast<const QRgb *>(srcImg.constScanLine(y));
                QRgb *dstLine = reinterpret_cast<QRgb *>(invAlpha.scanLine(y));
                for (int x = 0; x < srcImg.width(); ++x) {
                    dstLine[x] = qRgba(255, 255, 255, 255 - qAlpha(srcLine[x]));
                }
            }

            // Dilate the inverted alpha
            QImage dilatedInv = dilateAlpha(invAlpha, strokeSize);

            // Invert back to get eroded alpha, extract the center region
            for (int y = 0; y < image.height(); ++y) {
                QRgb *erodedLine = reinterpret_cast<QRgb *>(eroded.scanLine(y));
                const QRgb *dilInvLine = reinterpret_cast<const QRgb *>(dilatedInv.constScanLine(y + strokeSize));
                for (int x = 0; x < image.width(); ++x) {
                    const int a = 255 - qAlpha(dilInvLine[x + strokeSize]);
                    erodedLine[x] = qRgba(255, 255, 255, qMax(0, a));
                }
            }
        }

        // Stroke region = original alpha - eroded alpha
        // Remove the eroded interior from the stroke
        {
            QPainter sp(&strokeImage);
            sp.setCompositionMode(QPainter::CompositionMode_DestinationOut);
            sp.drawImage(0, 0, eroded);
            sp.end();
        }

        if (border->fillType() == QPsdBorder::Pattern && border->patternFill()) {
            if (auto *psdScene = qobject_cast<QPsdScene *>(scene()))
                fillWithPattern(strokeImage, *border->patternFill(),
                                psdScene->patternImage(border->patternFill()->patternID()),
                                layer->rect().topLeft());
        }
        if (border->fillType() == QPsdBorder::Gradient)
            applyStrokeGradient(strokeImage, QRectF(QPointF(0, 0), QSizeF(image.size())), border);

        painter->save();
        painter->setOpacity(layer->opacity() * strokeOpacity);
        painter->drawImage(r, strokeImage);
        painter->restore();
    }

    if (layer->hasGradientOverlay() || layer->gradient()) {
        QImage gradientImage = layer->applyGradient(image);
        painter->setOpacity(layer->opacity());
        painter->drawImage(r.topLeft(), gradientImage);
    }
}

QT_END_NAMESPACE
