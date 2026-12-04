// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include "qpsdfolderitem.h"
#include <QtGui/QPainter>

QT_BEGIN_NAMESPACE

QPsdFolderItem::QPsdFolderItem(const QModelIndex &index, const QPsdFolderLayerItem *psdData, const QPsdAbstractLayerItem *maskItem, const QMap<quint32, QString> group, QGraphicsItem *parent)
    : QPsdAbstractItem(index, psdData, maskItem, group, parent)
{}

void QPsdFolderItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget)
{
    Q_UNUSED(option);
    Q_UNUSED(widget);

    const auto layer = this->layer<QPsdFolderLayerItem>();
    if (layer->artboardRect().isEmpty())
        return;
    if (layer->artboardBackground() == Qt::transparent)
        return;

    setMask(painter);

    // The artboard background lies under the artboard's contents. The artboard
    // name is a Photoshop UI label and is not part of the composite.
    painter->setPen(Qt::NoPen);
    painter->setBrush(layer->artboardBackground());
    painter->drawRect(boundingRect());
}

QRectF QPsdFolderItem::boundingRect() const
{
    // artboardRect() is in canvas coordinates
    const auto layer = this->layer<QPsdFolderLayerItem>();
    if (layer->artboardRect().isEmpty())
        return QPsdAbstractItem::boundingRect();
    return QRectF(layer->artboardRect().translated(-layer->rect().topLeft()));
}

QT_END_NAMESPACE
