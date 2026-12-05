// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef QPSDFOLDERITEM_H
#define QPSDFOLDERITEM_H

#include <QtPsdWidget/qpsdabstractitem.h>
#include <QtPsdGui/QPsdFolderLayerItem>

QT_BEGIN_NAMESPACE

class QPsdFolderItem : public QPsdAbstractItem
{
public:
    QPsdFolderItem(const QModelIndex &index, const QPsdFolderLayerItem *psdData, const QPsdAbstractLayerItem *maskItem, const QMap<quint32, QString> group, QGraphicsItem *parent = nullptr);

    QRectF boundingRect() const override;

    // Whether the group has a raster layer mask
    bool hasGroupMask() const;
    // Scale the alpha of the rendered subtree by the group's raster layer
    // mask. Outside the mask rectangle the mask's default colour applies.
    void applyGroupMask(QImage &content, const QPoint &deviceOffset, const QTransform &worldTransform) const override;

protected:
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget = nullptr) override;
};

QT_END_NAMESPACE

#endif // QPSDFOLDERITEM_H
