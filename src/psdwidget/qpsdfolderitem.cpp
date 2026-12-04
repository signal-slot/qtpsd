// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: BSD-3-Clause

#include "qpsdfolderitem.h"
#include <QtGui/QPainter>
#include <QtWidgets/QGraphicsEffect>

QT_BEGIN_NAMESPACE

// A raster layer mask on a group applies to the composited group, not to its
// children one by one: render the subtree, then scale its alpha by the mask.
// Outside the mask rectangle the mask's default colour applies.
class QPsdFolderMaskEffect : public QGraphicsEffect
{
public:
    QPsdFolderMaskEffect(const QPsdFolderItem *item, const QPsdFolderLayerItem *layer)
        : QGraphicsEffect(nullptr), m_item(item)
        , m_mask(layer->layerMask()), m_rect(layer->layerMaskRect())
        , m_default(layer->layerMaskDefaultColor()), m_density(layer->layerMaskDensity())
    {}

protected:
    void draw(QPainter *painter) override {
        QPoint offset;
        const QPixmap pixmap = sourcePixmap(Qt::DeviceCoordinates, &offset, QGraphicsEffect::NoPad);
        if (pixmap.isNull())
            return;
        // Device pixel -> document (scene) coordinates
        const QTransform docToDevice = m_item->sceneTransform().inverted() * painter->worldTransform();
        bool ok = false;
        const QTransform deviceToDoc = docToDevice.inverted(&ok);
        QImage image = pixmap.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        if (ok) {
            for (int y = 0; y < image.height(); ++y) {
                auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
                for (int x = 0; x < image.width(); ++x) {
                    if (!qAlpha(line[x]))
                        continue;
                    const QPointF doc = deviceToDoc.map(QPointF(offset.x() + x + 0.5, offset.y() + y + 0.5));
                    const int mx = qFloor(doc.x()) - m_rect.x();
                    const int my = qFloor(doc.y()) - m_rect.y();
                    int value = m_default;
                    if (mx >= 0 && mx < m_mask.width() && my >= 0 && my < m_mask.height())
                        value = m_mask.constScanLine(my)[mx];
                    // Density 0 means the mask has no effect
                    value = 255 - m_density * (255 - value) / 255;
                    const QRgb c = line[x];
                    line[x] = qRgba(qRed(c) * value / 255, qGreen(c) * value / 255,
                                    qBlue(c) * value / 255, qAlpha(c) * value / 255);
                }
            }
        }
        painter->save();
        painter->resetTransform();
        painter->drawImage(offset, image);
        painter->restore();
    }

private:
    const QPsdFolderItem *m_item;
    QImage m_mask;
    QRect m_rect;
    int m_default;
    int m_density;
};

QPsdFolderItem::QPsdFolderItem(const QModelIndex &index, const QPsdFolderLayerItem *psdData, const QPsdAbstractLayerItem *maskItem, const QMap<quint32, QString> group, QGraphicsItem *parent)
    : QPsdAbstractItem(index, psdData, maskItem, group, parent)
{
    if (!psdData->layerMask().isNull() && psdData->layerMask().format() == QImage::Format_Grayscale8)
        setGraphicsEffect(new QPsdFolderMaskEffect(this, psdData));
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
