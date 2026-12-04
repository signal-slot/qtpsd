// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include "qpsdplacedlayer.h"
#include "qpsddescriptor.h"

#include <QtCore/QLoggingCategory>

QT_BEGIN_NAMESPACE

Q_LOGGING_CATEGORY(lcQPsdPlacedLayer, "qt.psdcore.placedlayer")

class QPsdPlacedLayer::Private : public QSharedData
{
public:
    QByteArray uniqueID;
    quint32 pageNumber = 1;
    quint32 totalPages = 1;
    quint32 antiAliasPolicy = 16;
    quint32 placedLayerType = 0;
    double transform[8] = {};
    QPsdDescriptor warpDescriptor;
    QByteArray rawData;
};

QPsdPlacedLayer::QPsdPlacedLayer()
    : QPsdSection()
    , d(new Private)
{}

QPsdPlacedLayer::QPsdPlacedLayer(QIODevice *source, quint32 length)
    : QPsdPlacedLayer()
{
    // Placed Layer (replaced by SoLd in Photoshop CS3)
    auto cleanup = qScopeGuard([&] {
        // Q_ASSERT(length == 0);
    });

    // Type ( = 'plcL' )
    // Fixed part: type, version, >=1 byte unique id, 4 u32, 8 doubles, 2 u32
    constexpr quint32 kMinSize = 4 + 4 + 1 + 16 + 64 + 8;
    auto bail = [&](const char *reason) {
        qWarning("QPsdPlacedLayer: %s; skipping block", reason);
        source->skip(length);
        length = 0;
        d = new Private;
    };
    if (length < kMinSize) {
        bail("block too short");
        return;
    }
    const auto type = readByteArray(source, 4, &length);
    if (type != "plcL") {
        bail("bad signature");
        return;
    }

    // Version ( = 3)
    const auto version = readU32(source, &length);
    if (version != 3) {
        bail("unsupported version");
        return;
    }

    // Unique ID as a pascal string
    d->uniqueID = readPascalString(source, 1, &length);
    qCDebug(lcQPsdPlacedLayer) << "uniqueID" << d->uniqueID;

    //Page number
    d->pageNumber = readU32(source, &length);
    qCDebug(lcQPsdPlacedLayer) << "pageNumber" << d->pageNumber;

    // Total pages
    d->totalPages = readU32(source, &length);
    qCDebug(lcQPsdPlacedLayer) << "totalPages" << d->totalPages;

    // Anit alias policy
    d->antiAliasPolicy = readU32(source, &length);
    qCDebug(lcQPsdPlacedLayer) << "antiAliasPolicy" << d->antiAliasPolicy;

    // Placed layer type: 0 = unknown, 1 = vector, 2 = raster, 3 = image stack
    d->placedLayerType = readU32(source, &length);
    qCDebug(lcQPsdPlacedLayer) << "placedLayerType" << d->placedLayerType;

    //Transformation: 8 doubles for x,y location of transform points
    d->transform[0] = readDouble(source, &length);
    d->transform[1] = readDouble(source, &length);
    d->transform[2] = readDouble(source, &length);
    d->transform[3] = readDouble(source, &length);
    d->transform[4] = readDouble(source, &length);
    d->transform[5] = readDouble(source, &length);
    d->transform[6] = readDouble(source, &length);
    d->transform[7] = readDouble(source, &length);

    // Warp version ( = 0 )
    auto warpVersion = readU32(source, &length);
    qCDebug(lcQPsdPlacedLayer) << warpVersion;
    if (warpVersion != 0) {
        bail("unsupported warp version");
        return;
    }

    //Warp descriptor version ( = 16 )
    auto warpDescriptorVersion = readU32(source, &length);
    if (warpDescriptorVersion != 16) {
        bail("unsupported warp descriptor version");
        return;
    }

    // Descriptor for warping information
    d->warpDescriptor = QPsdDescriptor(source, &length);
}

QPsdPlacedLayer::QPsdPlacedLayer(const QPsdPlacedLayer &other)
    : QPsdSection(other)
    , d(other.d)
{}

QPsdPlacedLayer &QPsdPlacedLayer::operator=(const QPsdPlacedLayer &other)
{
    if (this != &other) {
        QPsdSection::operator=(other);
        d.operator=(other.d);
    }
    return *this;
}

QPsdPlacedLayer::~QPsdPlacedLayer() = default;

QByteArray QPsdPlacedLayer::uniqueId() const
{
    return d->uniqueID;
}

QByteArray QPsdPlacedLayer::rawData() const
{
    return d->rawData;
}

void QPsdPlacedLayer::setRawData(const QByteArray &data)
{
    d->rawData = data;
}

void QPsdPlacedLayer::write(QIODevice *dest) const
{
    if (!d->rawData.isEmpty()) {
        dest->write(d->rawData);
        return;
    }
    dest->write("plcL", 4);
    writeU32(dest, 3); // version
    writePascalString(dest, d->uniqueID, 1);
    writeU32(dest, d->pageNumber);
    writeU32(dest, d->totalPages);
    writeU32(dest, d->antiAliasPolicy);
    writeU32(dest, d->placedLayerType);
    for (int i = 0; i < 8; ++i)
        writeDouble(dest, d->transform[i]);
    writeU32(dest, 0);  // warp version
    writeU32(dest, 16); // warp descriptor version
    d->warpDescriptor.write(dest);
}

QT_END_NAMESPACE
