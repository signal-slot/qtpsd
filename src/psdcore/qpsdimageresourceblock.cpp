// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdimageresourceblock.h"

QT_BEGIN_NAMESPACE

class QPsdImageResourceBlock::Private : public QSharedData
{
public:
    Private();
    quint16 id;
    QByteArray name;
    QByteArray data;
};

QPsdImageResourceBlock::Private::Private()
    : id(0)
{}

QPsdImageResourceBlock::QPsdImageResourceBlock()
    : QPsdSection()
    , d(new Private)
{}

QPsdImageResourceBlock::QPsdImageResourceBlock(QIODevice *source)
    : QPsdImageResourceBlock()
{
    // Image Resource Blocks
    // https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/#50577409_46269

    // A block that is cut off by the end of the device cannot be read, and
    // nothing can follow it. Closing the device is how sections tell their
    // callers to stop (see QPsdImageResources and QPsdParser::load).
    const auto truncated = [&]() {
        source->close();
        setErrorString("Image resource block truncated"_L1);
    };

    // Signature (4) + identifier (2) + name (at least 2) + length (4)
    if (boundedLength(source, 12) < 12) {
        truncated();
        return;
    }

    // Signature: '8BIM'
    const auto signature = source->read(4);
    if (signature != "8BIM") {
        setErrorString("Signature mismatch"_L1);
        return;
    }

    // Unique identifier for the resource. Image resource IDs contains a list of resource IDs used by Photoshop.
    d->id = readU16(source);

    // Name: Pascal string, padded to make the size even (a null name consists of two bytes of 0)
    d->name = readPascalString(source, 2);

    if (boundedLength(source, 4) < 4) {
        truncated();
        return;
    }

    // Length of image resource section. The length may be zero.
    const quint32 length = readU32(source);
    if (boundedLength(source, length) < length) {
        qWarning("QPsdImageResourceBlock: resource %u claims %u bytes with only %llu left",
                 uint(d->id), length, boundedLength(source, length));
        truncated();
        return;
    }
    // The data is padded to make the size even; the pad byte of the last
    // block may be missing.
    EnsureSeek es(source, boundedLength(source, quint64(length) + (length & 1)));

    // The resource data, described in the sections on the individual resource types. It is padded to make the size even.
    // https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/#50577409_34945
    d->data = readByteArray(source, length); // TODO: parse data
}

QPsdImageResourceBlock::QPsdImageResourceBlock(const QPsdImageResourceBlock &other)
    : QPsdSection(other)
    , d(other.d)
{}

QPsdImageResourceBlock &QPsdImageResourceBlock::operator=(const QPsdImageResourceBlock &other)
{
    if (this != &other) {
        QPsdSection::operator=(other);
        d.operator=(other.d);
    }
    return *this;
}

QPsdImageResourceBlock::~QPsdImageResourceBlock() = default;


quint16 QPsdImageResourceBlock::id() const
{
    return d->id;
}

QByteArray QPsdImageResourceBlock::name() const
{
    return d->name;
}

QByteArray QPsdImageResourceBlock::data() const
{
    return d->data;
}

void QPsdImageResourceBlock::setId(quint16 id)
{
    d->id = id;
}

void QPsdImageResourceBlock::setName(const QByteArray &name)
{
    d->name = name;
}

void QPsdImageResourceBlock::setData(const QByteArray &data)
{
    d->data = data;
}

QT_END_NAMESPACE
