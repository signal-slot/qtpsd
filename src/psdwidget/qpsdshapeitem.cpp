// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include "qpsdshapeitem.h"
#include "qpsdblur_p.h"
#include "qpsdcustomblend_p.h"

#include <QtCore/QCborMap>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtMath>
#include <QtPsdCore/QPsdVectorMaskSetting>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/qpsdgradientsampler.h>
#include <QtPsdWidget/QPsdScene>

// Brush for a gradient-filled stroke effect, laid out over `box`
static QBrush strokeGradientBrush(const QPsdBorder *border, const QRectF &box)
{
    const auto spec = QtPsdGui::gradientSpecFromDescriptor(border->gradient(), border->gradientMethod(),
                                                          border->isGradientReversed());
    if (spec.colorStops.isEmpty() || box.isEmpty())
        return QBrush(border->color());
    QGradientStops stops = QtPsdGui::gradientStops(spec, 64);
    const QByteArray type = border->gradientType();
    const double a = qDegreesToRadians(border->gradientAngle());
    const double ca = std::cos(a), sa = std::sin(a);
    const double scale = border->gradientScale();
    const QPointF c = box.center();
    const double hw = box.width() / 2, hh = box.height() / 2;

    if (type == "Rdl ") {
        QRadialGradient g(c, qMax(1e-6, std::hypot(hw, hh) * scale));
        g.setStops(stops);
        g.setSpread(QGradient::PadSpread);
        return QBrush(g);
    }
    if (type == "Angl") {
        QConicalGradient g(c, border->gradientAngle());
        g.setStops(stops);
        return QBrush(g);
    }
    const double half = qMax(1e-6, (std::abs(hw * ca) + std::abs(hh * sa)) * scale);
    // Reflected / diamond: approximate with a mirrored linear gradient
    if (type == "Rflc" || type == "Dmnd") {
        QGradientStops mirrored;
        for (auto it = stops.crbegin(); it != stops.crend(); ++it)
            mirrored.append({0.5 - it->first * 0.5, it->second});
        for (const auto &st : std::as_const(stops))
            mirrored.append({0.5 + st.first * 0.5, st.second});
        stops = mirrored;
    }
    // Position 0 at the start, which is opposite to the gradient direction
    QLinearGradient g(c.x() - ca * half, c.y() + sa * half, c.x() + ca * half, c.y() - sa * half);
    g.setStops(stops);
    return QBrush(g);
}

static void drawShapePath(QPainter *p, const QPsdAbstractLayerItem::PathInfo &pathInfo)
{
    switch (pathInfo.type) {
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
        // Axis-aligned rectangles: disable AA to match Figma's crisp pixel rendering
        p->setRenderHint(QPainter::Antialiasing, false);
        p->drawRect(pathInfo.rect);
        p->setRenderHint(QPainter::Antialiasing, true);
        break;
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
        p->drawRoundedRect(pathInfo.rect, pathInfo.radius, pathInfo.radius);
        break;
    default:
        p->drawPath(pathInfo.path);
        break;
    }
}

// 8-bit coverage of the shape path within the layer-local rect
static QImage shapeCoverage(const QPsdAbstractLayerItem::PathInfo &pathInfo,
                            const QRect &fallbackRect, const QSize &size)
{
    QImage mask(size, QImage::Format_ARGB32_Premultiplied);
    mask.fill(Qt::transparent);
    QPainter mp(&mask);
    mp.setRenderHint(QPainter::Antialiasing);
    mp.setPen(Qt::NoPen);
    mp.setBrush(Qt::white);
    if (pathInfo.type == QPsdAbstractLayerItem::PathInfo::None)
        mp.drawRect(QRect(QPoint(0, 0), fallbackRect.size()));
    else
        drawShapePath(&mp, pathInfo);
    mp.end();
    return mask;
}

// Outline of the shape in layer coordinates
static QPainterPath shapeOutline(const QPsdAbstractLayerItem::PathInfo &pathInfo, const QSize &layerSize)
{
    QPainterPath path;
    switch (pathInfo.type) {
    case QPsdAbstractLayerItem::PathInfo::None:
        path.addRect(QRectF(QPointF(0, 0), QSizeF(layerSize)));
        break;
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
        path.addRect(pathInfo.rect);
        break;
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
        path.addRoundedRect(pathInfo.rect, pathInfo.radius, pathInfo.radius);
        break;
    default:
        path = pathInfo.path;
        break;
    }
    return path;
}

// How far the stroke effect reaches outside the shape
static qreal strokeEffectOutset(const QPsdBorder *border)
{
    switch (border->position()) {
    case QPsdBorder::Outer:
        return border->size();
    case QPsdBorder::Center:
        return border->size() / 2.0;
    case QPsdBorder::Inner:
        break;
    }
    return 0;
}

// Stroke layer effect (FrFX): a band of the stroke's width outside, inside
// or centred on the shape outline, drawn over the layer's fill. A gradient
// is laid out over the shape bounds grown by the part of the band outside.
static void paintStrokeEffect(QPainter *p, const QPsdBorder *border, const QPainterPath &outline,
                              const QSize &layerSize, const QBrush &patternBrush, qreal opacity)
{
    const qreal size = border->size();
    if (size <= 0 || outline.isEmpty())
        return;
    const auto position = border->position();
    const qreal outset = strokeEffectOutset(border);
    const QRectF shapeBounds = outline.boundingRect();

    QBrush brush(border->color());
    if (border->fillType() == QPsdBorder::Pattern && patternBrush.style() != Qt::NoBrush)
        brush = patternBrush;
    else if (border->fillType() == QPsdBorder::Gradient)
        brush = strokeGradientBrush(border, shapeBounds.adjusted(-outset, -outset, outset, outset));

    // Stroke at twice the width and keep the half on the wanted side, with
    // the shape's antialiased coverage, in an image of its own
    // (QPsdBorder caps the size; the outline comes from the file too, so the
    // band is limited to the layer grown by the stroke)
    const QRectF limit = QRectF(QPointF(0, 0), QSizeF(layerSize)).adjusted(-size - 2, -size - 2, size + 2, size + 2);
    const QRect area = shapeBounds.adjusted(-size - 2, -size - 2, size + 2, size + 2).intersected(limit).toAlignedRect();
    if (area.isEmpty())
        return;
    QImage band(area.size(), QImage::Format_ARGB32_Premultiplied);
    if (band.isNull())
        return;
    band.fill(Qt::transparent);
    QPainter bp(&band);
    bp.setRenderHint(QPainter::Antialiasing);
    bp.translate(-area.topLeft());
    QPen pen(brush, position == QPsdBorder::Center ? size : size * 2);
    // The band outside a corner is rounded, inside it stays sharp
    pen.setJoinStyle(position == QPsdBorder::Inner ? Qt::MiterJoin : Qt::RoundJoin);
    pen.setMiterLimit(size * 4);
    bp.strokePath(outline, pen);
    if (position != QPsdBorder::Center) {
        bp.setCompositionMode(position == QPsdBorder::Outer ? QPainter::CompositionMode_DestinationOut
                                                            : QPainter::CompositionMode_DestinationIn);
        bp.fillPath(outline, Qt::black);
    }
    bp.end();

    p->save();
    p->setOpacity(opacity);
    p->drawImage(area.topLeft(), band);
    p->restore();
}

static void renderShapeInnerEffects(QPainter *p, const QPsdShapeLayerItem *layer,
                                    const QPsdAbstractLayerItem::PathInfo &pathInfo)
{
    const QCborMap satin = layer->satin();
    const QCborMap glow = layer->innerGlow();
    if (satin.isEmpty() && glow.isEmpty())
        return;
    const QSize size = layer->rect().size();
    if (size.isEmpty())
        return;

    const QImage mask = shapeCoverage(pathInfo, layer->rect(), size);
    const int w = size.width();
    const int h = size.height();
    auto alphaAt = [&](int x, int y) -> int {
        return qAlpha(reinterpret_cast<const QRgb *>(mask.constScanLine(y))[x]);
    };
    auto blend = [&](const QCborMap &params, const QVector<float> &field) {
        const QImage fx = psdEffectColorImage(w, h, QColor(params.value(QLatin1String("color")).toString()),
                                              field, params.value(QLatin1String("opacity")).toDouble(1.0), alphaAt);
        drawCustomBlended(p, fx, QRectF(QPointF(0, 0), QSizeF(size)),
                          QPsdBlend::from(params.value(QLatin1String("mode")).toString().toLatin1()), 1.0);
    };

    if (!satin.isEmpty()) {
        blend(satin, psdSatinField(w, h, satin.value(QLatin1String("angle")).toDouble(),
                                   satin.value(QLatin1String("distance")).toDouble(),
                                   satin.value(QLatin1String("size")).toDouble(),
                                   satin.value(QLatin1String("invert")).toBool(), alphaAt));
    }
    if (!glow.isEmpty()) {
        blend(glow, psdInnerGlowField(psdDistanceFromEdge(w, h, alphaAt),
                                      glow.value(QLatin1String("size")).toDouble(),
                                      glow.value(QLatin1String("center")).toBool()));
    }
}

// Paint a vector stroke (vstk) whose content is a pattern with that pattern:
// scaled, rotated by the pattern angle and shifted by its phase, anchored at
// the document origin like pattern fills. The stroke opacity, kept in the pen
// colour's alpha, is applied to the pattern image.
static void setStrokePatternBrush(QPen *pen, const QPsdShapeLayerItem *layer, const QPsdScene *scene)
{
    if (!scene)
        return;
    QImage patternImage = scene->patternImage(layer->strokePatternId());
    if (patternImage.isNull())
        return;
    const qreal sc = layer->strokePatternScale();
    if (sc != 1.0 && sc > 0) {
        patternImage = patternImage.scaled(qMax(1, qRound(patternImage.width() * sc)),
                                           qMax(1, qRound(patternImage.height() * sc)),
                                           Qt::IgnoreAspectRatio,
                                           Qt::SmoothTransformation);
    }
    const int alpha = pen->color().alpha();
    if (alpha < 255) {
        patternImage = patternImage.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QPainter ip(&patternImage);
        ip.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        ip.fillRect(patternImage.rect(), QColor(0, 0, 0, alpha));
    }
    QBrush brush(patternImage);
    const QTransform transform = QPsdPatternFill::brushTransform(layer->strokePatternAngle(),
                                                                 layer->strokePatternPhase(),
                                                                 -QPointF(layer->rect().topLeft()));
    if (!transform.isIdentity())
        brush.setTransform(transform);
    pen->setBrush(brush);
}

QPsdShapeItem::QPsdShapeItem(const QModelIndex &index, const QPsdShapeLayerItem *psdData, const QPsdAbstractLayerItem *maskItem, const QMap<quint32, QString> group, QGraphicsItem *parent)
    : QPsdAbstractItem(index, psdData, maskItem, group, parent)
{}

void QPsdShapeItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget)
{
    Q_UNUSED(option);
    Q_UNUSED(widget);

    const auto *layer = this->layer<QPsdShapeLayerItem>();
    const auto pathInfo = layer->pathInfo();
    const QPsdBorder *border = layer->border() && layer->border()->isEnable() ? layer->border() : nullptr;

    // The vector mask of a shape layer is its shape, which also bounds the
    // fill; a stroke effect reaching outside the shape must not be clipped
    // by it
    const bool strokeOutside = border && pathInfo.type != QPsdAbstractLayerItem::PathInfo::None
            && strokeEffectOutset(border) > 0;
    setMask(painter, !strokeOutside);

    // Drop shadow rendering (from dropShadow QCborMap, e.g. Figma import)
    const auto shadow = layer->dropShadow();
    if (!shadow.isEmpty()
        && pathInfo.type != QPsdAbstractLayerItem::PathInfo::None) {
        const QColor shadowColor(shadow.value(QLatin1String("color")).toString());
        const qreal shadowOpacity = shadow.value(QLatin1String("opacity")).toDouble(1.0);
        const qreal angle = shadow.value(QLatin1String("angle")).toDouble(0);
        const qreal distance = shadow.value(QLatin1String("distance")).toDouble(0);
        const qreal blur = shadow.value(QLatin1String("size")).toDouble(0);
        const qreal spread = shadow.value(QLatin1String("spread")).toDouble(0);

        const qreal angleRad = qDegreesToRadians(angle);
        const QPointF offset(qCos(angleRad) * distance, qSin(angleRad) * distance);

        // Render shape silhouette with shadow color, expanded by spread
        const QSize shapeSize = layer->rect().size();
        const QColor transparentShadow(shadowColor.red(), shadowColor.green(), shadowColor.blue(), 0);
        const int spreadPx = qRound(spread);
        QImage silhouette(shapeSize + QSize(spreadPx * 2, spreadPx * 2), QImage::Format_ARGB32);
        silhouette.fill(transparentShadow);
        {
            QPainter sp(&silhouette);
            sp.setRenderHint(QPainter::Antialiasing);
            sp.setPen(Qt::NoPen);
            sp.setBrush(shadowColor);
            // Offset and expand the shape path by spread amount
            sp.translate(spreadPx, spreadPx);
            if (spread > 0) {
                QPen spreadPen(shadowColor, spread * 2.0);
                spreadPen.setJoinStyle(Qt::MiterJoin);
                sp.setPen(spreadPen);
            }
            drawShapePath(&sp, pathInfo);
        }

        // Apply blur (3-pass box blur approximates gaussian)
        // Figma "radius" = CSS blur-radius ≈ 2σ, so halve for box blur radius
        if (blur > 0) {
            const int blurRadius = qMax(1, static_cast<int>(blur / 2.0 + 0.5));
            const int margin = blurRadius * 2;
            QImage expanded(silhouette.width() + margin * 2,
                            silhouette.height() + margin * 2,
                            QImage::Format_ARGB32);
            expanded.fill(transparentShadow);
            QPainter ep(&expanded);
            ep.drawImage(margin, margin, silhouette);
            ep.end();
            boxBlurAlpha(expanded, blurRadius);
            boxBlurAlpha(expanded, blurRadius);
            boxBlurAlpha(expanded, blurRadius);
            painter->save();
            painter->setOpacity(shadowOpacity);
            painter->drawImage(offset.toPoint() - QPoint(margin + spreadPx, margin + spreadPx), expanded);
            painter->restore();
        } else {
            painter->save();
            painter->setOpacity(shadowOpacity);
            painter->drawImage(offset.toPoint() - QPoint(spreadPx, spreadPx), silhouette);
            painter->restore();
        }
    }

    // Determine the effective blend mode
    const auto blendMode = groupCompositionMode() != QPainter::CompositionMode_SourceOver
        ? QPsdBlend::Mode::Normal
        : layer->record().blendMode();
    // Blend If ranges need the backdrop pixels, so they take the custom path too
    const auto &blendingRanges = layer->record().layerBlendingRangesData();
    const bool useCustomBlend = psdNeedsCustomBlend(blendMode, blendingRanges);

    if (!useCustomBlend) {
        const auto compositionMode = groupCompositionMode() != QPainter::CompositionMode_SourceOver
            ? groupCompositionMode()
            : QtPsdGui::compositionMode(layer->record().blendMode());
        painter->setCompositionMode(compositionMode);
        painter->setOpacity(abstractLayer()->opacity() * abstractLayer()->fillOpacity());
    }
    painter->setRenderHint(QPainter::Antialiasing);

    // Check for raster layer mask - if present, render shape into a temp image
    // so we can apply per-pixel alpha masking (same technique as QPsdImageItem)
    const QImage layerMask = layer->layerMask();
    const bool hasMask = !layerMask.isNull();
    const bool needTempImage = hasMask || useCustomBlend;

    QImage tempImage;
    QPainter tempPainterObj;
    QPainter *p = painter;

    // The stroke effect may reach outside the layer bounds
    const int tempMargin = border ? qCeil(strokeEffectOutset(border)) + 1 : 0;

    if (needTempImage) {
        tempImage = QImage(layer->rect().size().grownBy(QMargins(tempMargin, tempMargin, tempMargin, tempMargin)),
                           QImage::Format_ARGB32);
        tempImage.fill(Qt::transparent);
        tempPainterObj.begin(&tempImage);
        tempPainterObj.setRenderHint(QPainter::Antialiasing);
        tempPainterObj.translate(tempMargin, tempMargin);
        p = &tempPainterObj;
    }

    const auto *gradient = layer->gradient();
    const auto *patternFill = layer->patternFill();
    if (layer->hasGradientOverlay()) {
        // Per-pixel sampled overlay in layer coordinates, composited over the
        // solid fill so that a partially opaque overlay keeps the fill visible
        QImage fill(layer->rect().size(), QImage::Format_ARGB32_Premultiplied);
        const QBrush fillBrush = layer->brush();
        fill.fill(fillBrush.style() == Qt::SolidPattern ? fillBrush.color() : QColor(Qt::transparent));
        QPainter fp(&fill);
        fp.setOpacity(layer->gradientOpacity());
        fp.drawImage(0, 0, layer->gradientOverlayImage(fill.size()));
        fp.end();
        p->setPen(Qt::NoPen);
        p->setBrush(QBrush(fill));
    } else if (gradient) {
        p->setPen(Qt::NoPen);
        p->setBrush(QBrush(*gradient));
    } else if (patternFill) {
        auto *psdScene = qobject_cast<QPsdScene *>(scene());
        if (psdScene) {
            QImage patternImage = psdScene->patternImage(patternFill->patternID());
            if (!patternImage.isNull()) {
                qreal sc = patternFill->scale() / 100.0;
                if (sc != 1.0 && sc > 0) {
                    patternImage = patternImage.scaled(
                        qRound(patternImage.width() * sc),
                        qRound(patternImage.height() * sc),
                        Qt::IgnoreAspectRatio,
                        Qt::SmoothTransformation);
                }

                QBrush brush(patternImage);

                const QTransform transform = patternFill->brushTransform(-QPointF(layer->rect().topLeft()));
                if (!transform.isIdentity())
                    brush.setTransform(transform);

                p->setPen(Qt::NoPen);
                p->setBrush(brush);
            }
        }
    } else if (!layer->vscgPatternId().isEmpty()) {
        auto *psdScene = qobject_cast<QPsdScene *>(scene());
        if (psdScene) {
            QImage patternImage = psdScene->patternImage(layer->vscgPatternId());
            if (!patternImage.isNull()) {
                qreal sc = layer->vscgPatternScale();
                if (sc != 1.0 && sc > 0) {
                    patternImage = patternImage.scaled(
                        qRound(patternImage.width() * sc),
                        qRound(patternImage.height() * sc),
                        Qt::IgnoreAspectRatio,
                        Qt::SmoothTransformation);
                }

                QBrush brush(patternImage);

                const QTransform transform = QPsdPatternFill::brushTransform(layer->vscgPatternAngle(), QPointF(), -QPointF(layer->rect().topLeft()));
                if (!transform.isIdentity())
                    brush.setTransform(transform);

                p->setPen(Qt::NoPen);
                p->setBrush(brush);
            }
        }
    } else {
        QPen pen = layer->pen();
        if (!layer->strokePatternId().isEmpty() && pen.style() != Qt::NoPen)
            setStrokePatternBrush(&pen, layer, qobject_cast<QPsdScene *>(scene()));
        p->setPen(pen);
        p->setBrush(layer->brush());
    }

    const auto strokeAlignment = layer->strokeAlignment();
    if (strokeAlignment == QPsdShapeLayerItem::StrokeInside && p->pen().style() != Qt::NoPen) {
        // For "inside" stroke: draw fill first, then clip to path and draw stroke with 2x width
        QPen strokePen = p->pen();
        QBrush fillBrush = p->brush();

        // Draw fill without stroke
        p->setPen(Qt::NoPen);
        p->setBrush(fillBrush);
        switch (pathInfo.type) {
        case QPsdAbstractLayerItem::PathInfo::None:
            p->drawRect(QRect(QPoint(0, 0), layer->rect().size()));
            break;
        case QPsdAbstractLayerItem::PathInfo::Rectangle:
            p->drawRect(pathInfo.rect);
            break;
        case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
            p->drawRoundedRect(pathInfo.rect, pathInfo.radius, pathInfo.radius);
            break;
        default:
            p->drawPath(pathInfo.path);
            break;
        }

        // Draw stroke clipped to inside of the path
        p->save();
        switch (pathInfo.type) {
        case QPsdAbstractLayerItem::PathInfo::None: {
            QPainterPath clipPath;
            clipPath.addRect(QRect(QPoint(0, 0), layer->rect().size()));
            p->setClipPath(clipPath, Qt::IntersectClip);
            break;
        }
        case QPsdAbstractLayerItem::PathInfo::Rectangle: {
            QPainterPath clipPath;
            clipPath.addRect(pathInfo.rect);
            p->setClipPath(clipPath, Qt::IntersectClip);
            break;
        }
        case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: {
            QPainterPath clipPath;
            clipPath.addRoundedRect(pathInfo.rect, pathInfo.radius, pathInfo.radius);
            p->setClipPath(clipPath, Qt::IntersectClip);
            break;
        }
        default:
            p->setClipPath(pathInfo.path, Qt::IntersectClip);
            break;
        }
        strokePen.setWidthF(strokePen.widthF() * 2.0);
        if (strokePen.style() == Qt::CustomDashLine) {
            QVector<qreal> pattern = strokePen.dashPattern();
            for (int i = 0; i < pattern.size(); ++i) {
                pattern[i] /= 2.0;
            }
            strokePen.setDashPattern(pattern);
            strokePen.setDashOffset(strokePen.dashOffset() / 2.0);
        }
        p->setPen(strokePen);
        p->setBrush(Qt::NoBrush);
        switch (pathInfo.type) {
        case QPsdAbstractLayerItem::PathInfo::None:
            p->drawRect(QRect(QPoint(0, 0), layer->rect().size()));
            break;
        case QPsdAbstractLayerItem::PathInfo::Rectangle:
            p->drawRect(pathInfo.rect);
            break;
        case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
            p->drawRoundedRect(pathInfo.rect, pathInfo.radius, pathInfo.radius);
            break;
        default:
            p->drawPath(pathInfo.path);
            break;
        }
        p->restore();
    } else if (strokeAlignment == QPsdShapeLayerItem::StrokeOutside && p->pen().style() != Qt::NoPen) {
        // For "outside" stroke: expand rect so inner edge of stroke aligns with shape boundary
        const auto dw = p->pen().widthF() / 2.0;
        switch (pathInfo.type) {
        case QPsdAbstractLayerItem::PathInfo::None:
            p->drawRect(QRect(QPoint(0, 0), layer->rect().size()));
            break;
        case QPsdAbstractLayerItem::PathInfo::Rectangle:
            p->drawRect(pathInfo.rect.adjusted(-dw, -dw, dw, dw));
            break;
        case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
            p->drawRoundedRect(pathInfo.rect.adjusted(-dw, -dw, dw, dw), pathInfo.radius + dw, pathInfo.radius + dw);
            break;
        default:
            p->drawPath(pathInfo.path);
            break;
        }
    } else if (pathInfo.type == QPsdAbstractLayerItem::PathInfo::None) {
        p->drawRect(QRect(QPoint(0, 0), layer->rect().size()));
    } else {
        // For "center" stroke (or no stroke): Qt centers stroke on path boundary by default
        drawShapePath(p, pathInfo);
    }

    // Inner shadow rendering (drawn on top of shape, clipped to shape boundary)
    const auto innerShadowMap = layer->innerShadow();
    if (!innerShadowMap.isEmpty()
        && pathInfo.type != QPsdAbstractLayerItem::PathInfo::None) {
        const QColor isColor(innerShadowMap.value(QLatin1String("color")).toString());
        const qreal isOpacity = innerShadowMap.value(QLatin1String("opacity")).toDouble(1.0);
        const qreal isAngle = innerShadowMap.value(QLatin1String("angle")).toDouble(0);
        const qreal isDistance = innerShadowMap.value(QLatin1String("distance")).toDouble(0);
        const qreal isBlur = innerShadowMap.value(QLatin1String("size")).toDouble(0);

        const qreal isAngleRad = qDegreesToRadians(isAngle);
        const QPointF isOffset(qCos(isAngleRad) * isDistance, qSin(isAngleRad) * isDistance);

        // Approach: blur a padded shape silhouette, then invert alpha
        // The padding ensures blur has transparent pixels at shape edges
        const QSize shapeSize = layer->rect().size();
        // Scale blur radius: 3-pass box blur gives sigma ≈ r, so use r/3
        // to match Figma's inner shadow spread of ~radius pixels
        const int blurRadius = isBlur > 0 ? qMax(1, static_cast<int>(isBlur / 3.0 + 0.5)) : 0;
        const int margin = blurRadius * 2;

        QImage silhouette(shapeSize.width() + margin * 2,
                          shapeSize.height() + margin * 2,
                          QImage::Format_ARGB32);
        silhouette.fill(Qt::transparent);
        {
            QPainter sp(&silhouette);
            sp.setRenderHint(QPainter::Antialiasing);
            sp.translate(margin, margin);
            sp.setPen(Qt::NoPen);
            sp.setBrush(Qt::white);
            drawShapePath(&sp, pathInfo);
        }

        // Blur the silhouette — transparent padding lets blur attenuate at edges
        if (blurRadius > 0) {
            boxBlurAlpha(silhouette, blurRadius);
            boxBlurAlpha(silhouette, blurRadius);
            boxBlurAlpha(silhouette, blurRadius);
        }

        // Invert alpha and fill with shadow color
        for (int y = 0; y < silhouette.height(); ++y) {
            QRgb *scanLine = reinterpret_cast<QRgb *>(silhouette.scanLine(y));
            for (int x = 0; x < silhouette.width(); ++x) {
                scanLine[x] = qRgba(isColor.red(), isColor.green(), isColor.blue(),
                                     255 - qAlpha(scanLine[x]));
            }
        }

        // Clip to shape boundary and draw with offset
        p->save();
        QPainterPath clipPath;
        switch (pathInfo.type) {
        case QPsdAbstractLayerItem::PathInfo::Rectangle:
            clipPath.addRect(pathInfo.rect);
            break;
        case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
            clipPath.addRoundedRect(pathInfo.rect, pathInfo.radius, pathInfo.radius);
            break;
        default:
            clipPath = pathInfo.path;
            break;
        }
        p->setClipPath(clipPath, Qt::IntersectClip);
        p->setOpacity(isOpacity);
        p->drawImage(isOffset.toPoint() - QPoint(margin, margin), silhouette);
        p->restore();
    }

    // Inner effects clipped to the shape: color overlay, satin, inner glow.
    // They blend against the freshly drawn fill, so painting them here works
    // for both the direct and the temp-image path.
    renderShapeInnerEffects(p, layer, pathInfo);

    // The stroke effect goes over the fill and the inner effects
    if (border) {
        QBrush patternBrush(Qt::NoBrush);
        if (border->fillType() == QPsdBorder::Pattern && border->patternFill()) {
            if (auto *psdScene = qobject_cast<QPsdScene *>(scene())) {
                const auto *pf = border->patternFill();
                QImage patternImage = psdScene->patternImage(pf->patternID());
                if (!patternImage.isNull()) {
                    const qreal sc = pf->scale() / 100.0;
                    if (sc != 1.0 && sc > 0) {
                        patternImage = patternImage.scaled(
                            qRound(patternImage.width() * sc),
                            qRound(patternImage.height() * sc),
                            Qt::IgnoreAspectRatio,
                            Qt::SmoothTransformation);
                    }
                    patternBrush = QBrush(patternImage);
                    patternBrush.setTransform(pf->brushTransform(-QPointF(layer->rect().topLeft())));
                }
            }
        }
        // Fill opacity does not apply to layer effects. Inside the temp image
        // the layer's opacity (and, there, its fill opacity) comes when the
        // image is drawn
        const qreal strokeOpacity = border->opacity()
                * (needTempImage ? 1.0 : abstractLayer()->opacity());
        paintStrokeEffect(p, border, shapeOutline(pathInfo, layer->rect().size()), layer->rect().size(), patternBrush, strokeOpacity);
    }

    // Apply raster layer mask and/or custom blend, then draw result
    if (needTempImage) {
        tempPainterObj.end();

        // Apply raster layer mask if present
        if (hasMask) {
            const QRect maskRect = layer->layerMaskRect();
            const QRect layerRect = layer->rect();
            const int defaultColor = layer->layerMaskDefaultColor();
            const int density = layer->layerMaskDensity();

            for (int y = 0; y < tempImage.height(); ++y) {
                QRgb *scanLine = reinterpret_cast<QRgb *>(tempImage.scanLine(y));
                for (int x = 0; x < tempImage.width(); ++x) {
                    const int maskX = (layerRect.x() + x - tempMargin) - maskRect.x();
                    const int maskY = (layerRect.y() + y - tempMargin) - maskRect.y();

                    int maskValue = defaultColor;
                    if (maskX >= 0 && maskX < layerMask.width()
                        && maskY >= 0 && maskY < layerMask.height()) {
                        maskValue = qGray(layerMask.pixel(maskX, maskY));
                    }

                    // Apply density: scale mask effect (255=full, 0=no masking)
                    maskValue = 255 - density * (255 - maskValue) / 255;

                    const int alpha = qAlpha(scanLine[x]);
                    const int newAlpha = (alpha * maskValue) / 255;
                    scanLine[x] = qRgba(qRed(scanLine[x]), qGreen(scanLine[x]), qBlue(scanLine[x]), newAlpha);
                }
            }
        }

        if (useCustomBlend) {
            const qreal opacity = abstractLayer()->opacity() * abstractLayer()->fillOpacity();
            drawCustomBlended(painter, tempImage,
                              QRectF(QPointF(-tempMargin, -tempMargin), QSizeF(tempImage.size())),
                              blendMode, opacity, &blendingRanges);
        } else {
            painter->drawImage(-tempMargin, -tempMargin, tempImage);
        }
    }
}

QT_END_NAMESPACE
