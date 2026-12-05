// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdimageresources.h"

QT_BEGIN_NAMESPACE

class QPsdImageResources::Private : public QSharedData
{
public:
    Private();
    QList<QPsdImageResourceBlock> imageResourceBlocks;
};

QPsdImageResources::Private::Private()
{}

QPsdImageResources::QPsdImageResources()
    : QPsdSection()
    , d(new Private)
{}

QPsdImageResources::QPsdImageResources(QIODevice *source)
    : QPsdImageResources()
{
    // Image Resources Section
    // https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/#50577409_69883

    // Length of image resource section. The length may be zero.
    auto length = readU32(source);
    EnsureSeek es(source, length);

    // Image resources
    // Stop on a failed block, at end of device, or when nothing was consumed,
    // so a bad length can never make this loop spin.
    while (source->isOpen() && !source->atEnd() && es.bytesAvailable() > 8) {
        const qint64 before = source->pos();
        const QPsdImageResourceBlock block(source);
        if (!block.errorString().isEmpty())
            break;
        d->imageResourceBlocks.append(block);
        if (source->pos() <= before)
            break;
    }
}

QPsdImageResources::QPsdImageResources(const QPsdImageResources &other)
    : QPsdSection(other)
    , d(other.d)
{}

QPsdImageResources &QPsdImageResources::operator=(const QPsdImageResources &other)
{
    if (this != &other) {
        QPsdSection::operator=(other);
        d.operator=(other.d);
    }
    return *this;
}

QPsdImageResources::~QPsdImageResources() = default;

QList<QPsdImageResourceBlock> QPsdImageResources::imageResourceBlocks() const
{
    return d->imageResourceBlocks;
}

void QPsdImageResources::setImageResourceBlocks(const QList<QPsdImageResourceBlock> &blocks)
{
    d->imageResourceBlocks = blocks;
}

QT_END_NAMESPACE
