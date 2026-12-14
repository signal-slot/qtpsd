// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef QPSDABSTRACTITEM_H
#define QPSDABSTRACTITEM_H

#include <QtPsdWidget/qpsdwidgetglobal.h>
#include <QtPsdGui/QPsdAbstractLayerItem>

#include <QtGui/QPainter>
#include <QtWidgets/QGraphicsItem>
#include <QtCore/QPersistentModelIndex>

#include <functional>

QT_BEGIN_NAMESPACE

class QGraphicsEffect;

class Q_PSDWIDGET_EXPORT QPsdAbstractItem : public QGraphicsItem
{
    friend class QPsdLayerEffectsGraphicsEffect;
    friend class QPsdVectorMaskDensityEffect;
public:
    QPsdAbstractItem(const QModelIndex &index, const QPsdAbstractLayerItem *layer, const QPsdAbstractLayerItem *maskItem, const QMap<quint32, QString> group, QGraphicsItem *parent = nullptr);
    ~QPsdAbstractItem();

    quint32 id() const;
    QString name() const;
    const QPsdAbstractLayerItem *abstractLayer() const;
    QMap<quint32, QString> groupMap() const;
    QModelIndex modelIndex() const;

    QRectF boundingRect() const override;

    void setGroupCompositionMode(QPainter::CompositionMode mode);
    QPainter::CompositionMode groupCompositionMode() const;

    // A graphics effect that draws the layer effects of a group around its
    // rendered subtree and blends the result with `mode` and `opacity`.
    // Returns nullptr when the layer has no such effects.
    QGraphicsEffect *createLayerEffectsGraphicsEffect(QPsdBlend::Mode mode, qreal opacity);

protected:
    void setMask(QPainter *painter) const;
    // Without `ownVectorMask` the layer's own vector mask is left out (for a
    // shape layer, whose vector mask is its shape, when an effect such as an
    // outside stroke paints beyond the shape)
    void setMask(QPainter *painter, bool ownVectorMask) const;

    // Layer effects read from the layer's lmfx/lfx2 descriptor, or from the
    // legacy lrFX block when there is no descriptor: drop shadow, outer
    // glow, inner shadow and bevel and emboss.
    bool hasLayerEffects() const;
    // How far, in pixels, the effects reach outside the layer content
    int layerEffectsExtent() const;
    // Paint the effects that sit below the layer content (drop shadows,
    // outer glows). `content` is the layer content, drawn at `topLeft`.
    void paintEffectsBehind(QPainter *painter, const QImage &content, const QPoint &topLeft) const;
    // Blend the effects that sit on the layer content (inner shadows, bevel
    // and emboss) into `content`, restricted to its coverage.
    void applyEffectsInside(QImage &content) const;
    // The effects QtPsdGui reads into the layer item (QPsdAbstractLayerItem)
    // rather than into the list above: satin, inner glow, colour overlay,
    // pattern overlay, gradient overlay and strokes.
    bool hasContentEffects() const;
    // How far, in pixels, the stroke effects reach outside the layer content
    int strokeEffectsExtent() const;
    // Blend the satin and the inner glow into `content`, restricted to its
    // coverage
    void applySatinAndInnerGlow(QImage &content) const;
    // Blend the colour overlay and the pattern overlay into `content`, whose
    // top left pixel lies at `originInDocument` (the pattern tiles from the
    // document origin)
    void applyColorAndPatternOverlays(QImage &content, const QPoint &originInDocument) const;
    // Draw a layer rendered into `content` (at full opacity and normal
    // blending, drawn at `topLeft` in item coordinates) together with its
    // layer effects: the effects behind, the content shaded by the inside
    // effects and the overlays and faded by the fill opacity, the strokes,
    // all with the layer's blend mode, Blend If ranges and opacity. Below
    // full opacity the layer and its effects fade as one unit.
    // `drawContent`, when set, puts the finished content down at full layer
    // opacity instead of a QPainter draw with the layer's blend mode (the
    // text gamma of QPsdTextItem); it gets the content and its top left.
    using ContentDrawer = std::function<void(const QImage &content, const QPoint &topLeft)>;
    void paintContentWithEffects(QPainter *painter, QImage content, const QPoint &topLeft,
                                 const ContentDrawer &drawContent = {}) const;
    // Mask applied to the rendered subtree of a group before the group's
    // layer effects, blend mode or opacity. `content` is in device pixels
    // with its top left at `deviceOffset`; `worldTransform` maps the item's
    // coordinates to the device. Does nothing by default.
    virtual void applyGroupMask(QImage &content, const QPoint &deviceOffset, const QTransform &worldTransform) const;

    template<class T>
    const T *layer() const { return reinterpret_cast<const T *>(abstractLayer()); }

private:
    class Private;
    QScopedPointer<Private> d;
};

QT_END_NAMESPACE

#endif // QPSDABSTRACTITEM_H
