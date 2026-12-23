// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDSHAPELAYERITEM_H
#define QPSDSHAPELAYERITEM_H

#include <QtPsdGui/qpsdabstractlayeritem.h>

QT_BEGIN_NAMESPACE

class Q_PSDGUI_EXPORT QPsdShapeLayerItem : public QPsdAbstractLayerItem
{
public:
    enum StrokeAlignment { StrokeCenter, StrokeInside, StrokeOutside };

    QPsdShapeLayerItem(const QPsdLayerRecord &record);
    QPsdShapeLayerItem();
    ~QPsdShapeLayerItem() override;
    Type type() const override { return Shape; }

    QPen pen() const;
    QBrush brush() const;
    StrokeAlignment strokeAlignment() const;
    QPsdAbstractLayerItem::PathInfo pathInfo() const;

    // CMYK solid fills are converted through the document profile
    void setIccProfile(const QByteArray &iccProfile) override;

    void setPen(const QPen &pen);
    void setBrush(const QBrush &brush);
    void setStrokeAlignment(StrokeAlignment alignment);
    void setPathInfo(const PathInfo &info);

    QString vscgPatternId() const;
    qreal vscgPatternScale() const;
    qreal vscgPatternAngle() const;

    // Pattern content of a vector stroke (vstk strokeStyleContent with Ptrn);
    // the id is empty when the stroke is not a pattern stroke
    QString strokePatternId() const;
    qreal strokePatternScale() const;
    qreal strokePatternAngle() const;
    QPointF strokePatternPhase() const;

private:
    class Private;
    QScopedPointer<Private> d;
};

QT_END_NAMESPACE

#endif // QPSDSHAPELAYERITEM_H
