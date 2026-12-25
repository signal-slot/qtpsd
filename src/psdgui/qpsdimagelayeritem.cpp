// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdimagelayeritem.h"

#include <QtCore/QBuffer>
#include <QtGui/QImageReader>

QT_BEGIN_NAMESPACE

class QPsdImageLayerItem::Private
{
public:
    ImageFit fit = Unspecified;
    qreal tileScale = 0;
    QTransform transform;
    bool hasTransform = false;
};

QPsdImageLayerItem::QPsdImageLayerItem(const QPsdLayerRecord &record)
    : QPsdAbstractLayerItem(record)
    , d(new Private)
{}

QPsdImageLayerItem::QPsdImageLayerItem()
    : QPsdAbstractLayerItem()
    , d(new Private)
{}

QPsdImageLayerItem::~QPsdImageLayerItem() = default;

QPsdImageLayerItem::ImageFit QPsdImageLayerItem::imageFit() const { return d->fit; }
void QPsdImageLayerItem::setImageFit(ImageFit fit) { d->fit = fit; }
qreal QPsdImageLayerItem::tileScale() const { return d->tileScale; }
void QPsdImageLayerItem::setTileScale(qreal scale) { d->tileScale = scale; }
QTransform QPsdImageLayerItem::imageTransform() const { return d->transform; }
bool QPsdImageLayerItem::hasImageTransform() const { return d->hasTransform; }
void QPsdImageLayerItem::setImageTransform(const QTransform &transform)
{
    d->transform = transform;
    d->hasTransform = true;
}

QImage QPsdImageLayerItem::linkedImage() const
{
    const auto file = linkedFile();
    if (!file.type.isEmpty()) {
        QBuffer buffer;
        buffer.setData(file.data);
        buffer.open(QBuffer::ReadOnly);
        QImageReader reader(&buffer, file.type.trimmed());
        if (reader.canRead()) {
            QImage image;
            if (reader.read(&image)) {
                return image;
            }
            qWarning() << reader.errorString();
        } else {
            qWarning() << file.type << "not supported for" << file.name;
        }
    }
    return QImage();
}

QT_END_NAMESPACE
