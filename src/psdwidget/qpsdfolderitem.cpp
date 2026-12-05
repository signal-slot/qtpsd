// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include "qpsdfolderitem.h"
#include <QtGui/QPainter>
#include <QtWidgets/QGraphicsEffect>

QT_BEGIN_NAMESPACE

// A raster layer mask on a group applies to the composited group, not to its
// children one by one: render the subtree, then scale its alpha by the mask.
// Used when the group has no other group effect; the layer effects, blend and
// opacity effects of a group apply the mask themselves (applyGroupMask()).
class QPsdFolderMaskEffect : public QGraphicsEffect
{
public:
    QPsdFolderMaskEffect(const QPsdFolderItem *item)
        : QGraphicsEffect(nullptr), m_item(item)
    {}

protected:
    void draw(QPainter *painter) override {
        QPoint offset;
        const QPixmap pixmap = sourcePixmap(Qt::DeviceCoordinates, &offset, QGraphicsEffect::NoPad);
        if (pixmap.isNull())
            return;
        QImage image = pixmap.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        m_item->applyGroupMask(image, offset, painter->worldTransform());
        painter->save();
        painter->resetTransform();
        painter->drawImage(offset, image);
        painter->restore();
    }

private:
    const QPsdFolderItem *m_item;
};

QPsdFolderItem::QPsdFolderItem(const QModelIndex &index, const QPsdFolderLayerItem *psdData, const QPsdAbstractLayerItem *maskItem, const QMap<quint32, QString> group, QGraphicsItem *parent)
    : QPsdAbstractItem(index, psdData, maskItem, group, parent)
{
    if (hasGroupMask())
        setGraphicsEffect(new QPsdFolderMaskEffect(this));
}

bool QPsdFolderItem::hasGroupMask() const
{
    const QImage mask = layer<QPsdFolderLayerItem>()->layerMask();
    return !mask.isNull() && mask.format() == QImage::Format_Grayscale8;
}

void QPsdFolderItem::applyGroupMask(QImage &content, const QPoint &deviceOffset, const QTransform &worldTransform) const
{
    if (content.isNull() || !hasGroupMask())
        return;
    const auto layer = this->layer<QPsdFolderLayerItem>();
    const QImage mask = layer->layerMask();
    const QRect rect = layer->layerMaskRect();
    const int defaultColor = layer->layerMaskDefaultColor();
    const int density = layer->layerMaskDensity();

    // Device pixel -> document (scene) coordinates
    const QTransform docToDevice = sceneTransform().inverted() * worldTransform;
    bool ok = false;
    const QTransform deviceToDoc = docToDevice.inverted(&ok);
    if (!ok)
        return;
    if (content.format() != QImage::Format_ARGB32_Premultiplied
        && content.format() != QImage::Format_ARGB32)
        content = content.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const bool premultiplied = content.format() == QImage::Format_ARGB32_Premultiplied;
    for (int y = 0; y < content.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(content.scanLine(y));
        for (int x = 0; x < content.width(); ++x) {
            if (!qAlpha(line[x]))
                continue;
            const QPointF doc = deviceToDoc.map(QPointF(deviceOffset.x() + x + 0.5, deviceOffset.y() + y + 0.5));
            const int mx = qFloor(doc.x()) - rect.x();
            const int my = qFloor(doc.y()) - rect.y();
            int value = defaultColor;
            if (mx >= 0 && mx < mask.width() && my >= 0 && my < mask.height())
                value = mask.constScanLine(my)[mx];
            // Density 0 means the mask has no effect
            value = 255 - density * (255 - value) / 255;
            const QRgb c = line[x];
            if (premultiplied) {
                line[x] = qRgba(qRed(c) * value / 255, qGreen(c) * value / 255,
                                qBlue(c) * value / 255, qAlpha(c) * value / 255);
            } else {
                line[x] = qRgba(qRed(c), qGreen(c), qBlue(c), qAlpha(c) * value / 255);
            }
        }
    }
}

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
